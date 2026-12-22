"""นับคนในห้องด้วย YOLO แล้วส่งเฉพาะ "จำนวนคน" ไปที่ MQTT broker

ไม่บันทึกและไม่ส่งภาพออกจากเครื่องนี้

    python detect.py            ใช้งานจริง
    python detect.py --show     เปิดหน้าต่างดูกรอบที่ตรวจเจอ (กด q เพื่อออก)
    python detect.py --fake 3   ไม่ใช้กล้อง ส่งว่ามี 3 คน ไว้ทดสอบระบบ
"""

import argparse
import configparser
import json
import os
import ssl
import sys
import threading
import time
from collections import deque
from pathlib import Path

import certifi
import paho.mqtt.client as mqtt

HERE = Path(__file__).parent
PUBLISH_EVERY = 5.0   # ส่งซ้ำแม้จำนวนไม่เปลี่ยน ให้ ESP32 รู้ว่ากล้องยังทำงาน
SMOOTH_FRAMES = 3     # ใช้ค่ามากสุดจากกี่ภาพล่าสุด กันตัวเลขกระพริบ
PERSON = 0            # หมายเลขคลาส "คน" ของโมเดล COCO


class Camera:
    """อ่านภาพในเธรดแยกและเก็บเฉพาะภาพล่าสุด ไม่ให้ภาพค้างในบัฟเฟอร์จนช้ากว่าความจริง"""

    def __init__(self, source: str):
        self.source = int(source) if source.isdigit() else source
        self.frame = None
        self.lock = threading.Lock()
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        import cv2

        while True:
            cap = cv2.VideoCapture(self.source)
            while cap.isOpened():
                ok, frame = cap.read()
                if not ok:
                    break
                with self.lock:
                    self.frame = frame
            cap.release()
            print("[กล้อง] เปิดกล้องไม่ได้หรือภาพหลุด จะลองใหม่ใน 3 วินาที")
            time.sleep(3)

    def take(self):
        """คืนภาพใหม่ล่าสุด หรือ None ถ้ายังไม่มีภาพใหม่"""
        with self.lock:
            frame, self.frame = self.frame, None
        return frame


class Publisher:
    def __init__(self, cfg):
        base = f"classroom/{cfg['room']}/vision"
        self.topic, self.status = base, base + "/status"
        self.online = None
        self.client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"camera-{cfg['room']}-{os.getpid()}")
        self.client.username_pw_set(cfg["username"], cfg["password"])
        if cfg.getboolean("tls", fallback=True):
            self.client.tls_set_context(ssl.create_default_context(cafile=certifi.where()))
        self.client.will_set(self.status, "offline", qos=1, retain=True)
        self.client.on_connect = self._on_connect
        self.client.on_disconnect = lambda *a: print("[MQTT] หลุด กำลังต่อใหม่")
        self.client.reconnect_delay_set(1, 15)
        self.client.connect_async(cfg["host"], cfg.getint("port"), keepalive=20)
        self.client.loop_start()

    def _on_connect(self, client, userdata, flags, reason, properties):
        if reason.is_failure:
            print(f"[MQTT] เข้าไม่ได้: {reason} (ตรวจ username/password ใน config.ini)")
            return
        print("[MQTT] เชื่อมต่อแล้ว")
        if self.online is not None:
            client.publish(self.status, "online" if self.online else "offline", qos=1, retain=True)

    def set_online(self, online: bool):
        if online != self.online:
            self.online = online
            self.client.publish(self.status, "online" if online else "offline", qos=1, retain=True)

    def send(self, people: int):
        # ตอนหลุดไม่ต้องเข้าคิว ค่าเก่าไม่มีประโยชน์แล้ว
        if self.client.is_connected():
            self.client.publish(self.topic, json.dumps({"people": people}), qos=0)

    def close(self):
        if self.client.is_connected():
            self.client.publish(self.status, "offline", qos=1, retain=True).wait_for_publish(2)
        self.client.on_disconnect = None
        self.client.disconnect()
        self.client.loop_stop()


def make_counter(cfg, camera_cfg, show: bool):
    """คืนฟังก์ชันที่ให้จำนวนคน หรือ None ถ้ากล้องยังไม่มีภาพ"""
    import cv2
    from ultralytics import YOLO

    model = YOLO(cfg["model"])  # ครั้งแรกจะดาวน์โหลดโมเดลให้เอง
    camera = Camera(camera_cfg["source"])

    def count():
        frame = camera.take()
        if frame is None:
            return None
        result = model.predict(frame, classes=[PERSON], conf=cfg.getfloat("confidence"), verbose=False)[0]
        if show:
            cv2.imshow("YOLO", result.plot())
            if cv2.waitKey(1) & 0xFF == ord("q"):
                raise KeyboardInterrupt
        return len(result.boxes)

    return count


def main():
    parser = argparse.ArgumentParser(description="นับคนด้วย YOLO แล้วส่งไป MQTT")
    parser.add_argument("--config", type=Path, default=HERE / "config.ini")
    parser.add_argument("--show", action="store_true", help="เปิดหน้าต่างแสดงภาพ")
    parser.add_argument("--fake", type=int, metavar="N", help="ไม่ใช้กล้อง ส่งว่ามี N คน")
    args = parser.parse_args()

    # utf-8-sig: รองรับไฟล์ที่เซฟจาก Notepad ซึ่งอาจมี BOM นำหน้า
    cfg = configparser.ConfigParser(interpolation=None)
    if not cfg.read(args.config, encoding="utf-8-sig"):
        sys.exit(f"ไม่พบ {args.config} ให้คัดลอก config.example.ini เป็น config.ini แล้วใส่ค่าจริง")

    count = (lambda: args.fake) if args.fake is not None else make_counter(cfg["yolo"], cfg["camera"], args.show)
    interval = cfg.getfloat("yolo", "interval", fallback=1.0)
    out = Publisher(cfg["mqtt"])

    recent = deque(maxlen=SMOOTH_FRAMES)
    sent, sent_at, seen_at = None, 0.0, time.monotonic()
    try:
        while True:
            started = time.monotonic()
            n = count()
            if n is None:
                # กล้องไม่มีภาพ: ห้ามส่ง 0 เพราะ ESP32 จะเข้าใจผิดว่าห้องว่าง
                if started - seen_at > 10:
                    out.set_online(False)
                    recent.clear()
            else:
                seen_at = started
                out.set_online(True)
                recent.append(n)
                people = max(recent)
                if people != sent or started - sent_at >= PUBLISH_EVERY:
                    out.send(people)
                    if people != sent:
                        print(f"[YOLO] {time.strftime('%H:%M:%S')} เห็น {people} คน")
                    sent, sent_at = people, started
            time.sleep(max(0.05, interval - (time.monotonic() - started)))
    except KeyboardInterrupt:
        print("กำลังปิด")
    finally:
        out.close()


if __name__ == "__main__":
    main()
