/*
  LedTest: เปิด/ปิดไฟดวงเดียวผ่าน MQTT ไว้วัดดีเลย์ (ไม่มีตารางเรียน ไม่มีกล้อง)
  ใช้คู่กับหน้าเว็บ web/led-test.html

  1. คัดลอก secrets.h จากโฟลเดอร์ firmware/SmartClassroomAC มาไว้ข้างไฟล์นี้
  2. Board: ESP32 Dev Module, Library: PubSubClient
  3. Upload แล้วเปิด web/led-test.html

  ไฟ: GPIO 2 คือไฟสีฟ้าบนบอร์ด ESP32 ส่วนใหญ่ ไม่ต้องต่ออะไรเพิ่ม
      ถ้าจะต่อ LED เอง: GPIO 2 -> ตัวต้านทาน 220 โอห์ม -> ขายาว LED, ขาสั้น -> GND
*/

#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "secrets.h"

#define LED_PIN 2

#define TOPIC_BASE "classroom/" ROOM_ID "/ledtest/"
const char* T_CMD = TOPIC_BASE "cmd";        // เว็บส่ง "1 <เลขคำสั่ง>" = เปิด, "0 <เลขคำสั่ง>" = ปิด
const char* T_ACK = TOPIC_BASE "ack";        // ESP32 ส่งข้อความเดิมกลับหลังสั่งไฟแล้ว
const char* T_STATUS = TOPIC_BASE "status";  // online / offline

// ชุด Root CA ที่ฝังมากับ ESP32 Arduino core 3.x ขึ้นไป
extern const uint8_t caBundleStart[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t caBundleEnd[] asm("_binary_x509_crt_bundle_end");

WiFiClientSecure tls;
PubSubClient mqtt(tls);
String clientId;

void onMessage(char* topic, uint8_t* payload, unsigned int len) {
  char msg[32];
  if (len < 1 || len >= sizeof(msg)) return;
  memcpy(msg, payload, len);
  msg[len] = 0;
  if (msg[0] != '0' && msg[0] != '1') return;

  digitalWrite(LED_PIN, msg[0] == '1' ? HIGH : LOW);
  mqtt.publish(T_ACK, msg);
  Serial.printf("[LED] %s\n", msg[0] == '1' ? "ON" : "OFF");
}

void setup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  Serial.begin(115200);
  Serial.println("\nLED test starting (" ROOM_ID ")");

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // ปิดโหมดประหยัดไฟของ Wi-Fi ไม่งั้นคำสั่งจะช้าลงเป็นช่วง ๆ
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

#ifdef MQTT_CA_CERT
  tls.setCACert(MQTT_CA_CERT);
#else
  tls.setCACertBundle(caBundleStart, caBundleEnd - caBundleStart);
#endif

  clientId = String("ledtest-") + String((uint32_t)ESP.getEfuseMac(), HEX);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMessage);
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WiFi] connecting...");
    delay(1000);
    return;
  }
  if (!mqtt.connected()) {
    Serial.print("[MQTT] connecting... ");
    if (!mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS, T_STATUS, 1, true, "offline")) {
      Serial.printf("failed state=%d\n", mqtt.state());
      delay(3000);
      return;
    }
    Serial.println("ok");
    mqtt.publish(T_STATUS, "online", true);
    mqtt.subscribe(T_CMD, 1);
  }
  mqtt.loop();
  delay(1);
}
