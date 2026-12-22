// คัดลอกไฟล์นี้เป็น secrets.h (อยู่โฟลเดอร์เดียวกัน) แล้วใส่ค่าจริง
// secrets.h อยู่ใน .gitignore แล้ว ห้าม commit ขึ้น GitHub
#pragma once

#define WIFI_SSID     "YOUR_WIFI_NAME"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"

// จากหน้า Overview ของ deployment ใน EMQX Cloud (ไม่ต้องมี mqtts:// หรือเลข port)
#define MQTT_HOST     "xxxxxxxx.ala.asia-southeast1.emqxsl.com"
#define MQTT_PORT     8883

// ผู้ใช้สำหรับ ESP32 ที่สร้างในหน้า Access Control > Authentication
#define MQTT_USER     "esp32"
#define MQTT_PASS     "YOUR_ESP32_MQTT_PASSWORD"

// ชื่อห้อง ต้องตรงกับที่กรอกในหน้าเว็บและ config.ini ของกล้อง (a-z 0-9 และ - เท่านั้น)
#define ROOM_ID       "room1"

// ปกติไม่ต้องแตะ: ESP32 ใช้ชุด Root CA ที่มากับ Arduino core ตรวจใบรับรองให้เอง
// ถ้า Serial Monitor ขึ้นว่า TLS ไม่ผ่าน ให้โหลด CA จากหน้า Overview มาวางแล้วเอา // ออก
// #define MQTT_CA_CERT R"PEM(
// -----BEGIN CERTIFICATE-----
// ...
// -----END CERTIFICATE-----
// )PEM"
