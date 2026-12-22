// ส่วนที่คุยกับแอร์จริง ๆ เลือกแบบได้ที่ AC_DRIVER ใน settings.h
#pragma once
#include <Arduino.h>
#include "settings.h"

#if AC_DRIVER == AC_DRIVER_IR
#include <IRac.h>
#include <IRremoteESP8266.h>

static IRac irAc(IR_LED_PIN);

inline void acDriverBegin(bool) {
  if (!IRac::isProtocolSupported(AC_IR_PROTOCOL))
    Serial.println("[AC] AC_IR_PROTOCOL นี้ไลบรารีสั่งงานไม่ได้ ให้เปลี่ยนใน settings.h");
}

inline void acDriverApply(bool on, uint8_t tempC) {
  irAc.next.protocol = AC_IR_PROTOCOL;
  irAc.next.model = AC_IR_MODEL;
  irAc.next.mode = stdAc::opmode_t::kCool;
  irAc.next.celsius = true;
  irAc.next.degrees = tempC;
  irAc.next.fanspeed = stdAc::fanspeed_t::kAuto;
  irAc.next.power = on;
  bool ok = irAc.sendAc();
  Serial.printf("[AC] IR %s %u C %s\n", on ? "ON" : "OFF", tempC, ok ? "sent" : "FAILED");
}

#elif AC_DRIVER == AC_DRIVER_RELAY

inline void acDriverApply(bool on, uint8_t) {
  digitalWrite(RELAY_PIN, on == RELAY_ACTIVE_LOW ? LOW : HIGH);
  Serial.printf("[AC] relay %s\n", on ? "ON" : "OFF");
}

inline void acDriverBegin(bool on) {
  // ตั้งระดับก่อนเปิดขา รีเลย์จะได้ไม่กระตุกตอนบูต
  digitalWrite(RELAY_PIN, on == RELAY_ACTIVE_LOW ? LOW : HIGH);
  pinMode(RELAY_PIN, RELAY_ACTIVE_LOW ? OUTPUT_OPEN_DRAIN : OUTPUT);
  acDriverApply(on, 0);
}

#else
#error "AC_DRIVER ต้องเป็น AC_DRIVER_RELAY หรือ AC_DRIVER_IR"
#endif
