// ค่าตั้งของบอร์ด แก้ได้ตามอุปกรณ์จริง (รหัสผ่านอยู่ใน secrets.h ไม่ใช่ไฟล์นี้)
#pragma once

// ---------------- วิธีคุมแอร์ ----------------
#define AC_DRIVER_RELAY 1   // รีเลย์ เหมาะกับการทดลองบนโต๊ะ (พัดลม 12V / LED แทนแอร์)
#define AC_DRIVER_IR    2   // ส่งสัญญาณอินฟราเรดแทนรีโมต เหมาะกับแอร์จริง

#define AC_DRIVER AC_DRIVER_RELAY

// ---------------- รีเลย์ ----------------
#define RELAY_PIN 26
// บอร์ดรีเลย์ 5V แบบ active-LOW: ON = ดึงลง GND, OFF = ปล่อยลอย (open-drain)
// ถ้าเปลี่ยนเป็นบอร์ดที่ทำงานเมื่อได้ HIGH ให้ตั้งเป็น false
#define RELAY_ACTIVE_LOW true

// ---------------- อินฟราเรด ----------------
#define IR_LED_PIN 4
// ยี่ห้อ/โปรโตคอลของแอร์ ดูวิธีหาใน README หัวข้อ "ต่อกับแอร์จริง"
// เช่น DAIKIN, MITSUBISHI_AC, SAMSUNG_AC, LG2, PANASONIC_AC, GREE, HAIER_AC, COOLIX, MIDEA
#define AC_IR_PROTOCOL decode_type_t::DAIKIN
#define AC_IR_MODEL    1

// ---------------- อื่น ๆ ----------------
#define STATUS_LED_PIN 2              // LED บนบอร์ด ติดเมื่อต่อ broker ได้
#define TIMEZONE       "<+07>-7"      // เวลาไทย

// โหมดอัตโนมัติจะรออย่างน้อยเท่านี้หลังปิดแอร์ ก่อนเปิดใหม่ (ถนอมคอมเพรสเซอร์)
// การกดสั่งจากหน้าเว็บไม่ต้องรอ
#define MIN_OFF_SECONDS 180
