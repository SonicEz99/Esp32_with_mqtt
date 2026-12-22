// กติกาเปิด/ปิดแอร์ทั้งหมดอยู่ในไฟล์นี้ไฟล์เดียว
// ไม่ผูกกับฮาร์ดแวร์ จึงทดสอบบนคอมได้ (ดู tests/test_logic.cpp)
#pragma once

#include <ArduinoJson.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MAX_PERIODS 12

enum CellType : uint8_t {
  CELL_FREE = 0,     // ไม่มีเรียน / นอกเวลา
  CELL_CLASS = 1,    // เรียนในห้องนี้
  CELL_OUTSIDE = 2,  // เรียนข้างนอก
  CELL_LUNCH = 3     // พักกินข้าว
};

// ทำอย่างไรเมื่อไม่ใช่คาบเรียนในห้อง แต่กล้องยังเห็นคน
enum BreakRule : uint8_t {
  BREAK_KEEP = 0,   // ถ้าแอร์เปิดอยู่ให้เปิดต่อจนคนออกหมด (แต่ไม่เปิดใหม่ให้)
  BREAK_ON = 1,     // มีคนเมื่อไรก็เปิด แม้แอร์ปิดไปแล้ว
  BREAK_IGNORE = 2  // ไม่สนใจกล้อง หมดคาบแล้วปิดเลย
};

enum Mode : uint8_t { MODE_AUTO = 0, MODE_MANUAL_PERIOD = 1, MODE_MANUAL_HOLD = 2 };

// ค่าที่หน้าเว็บส่งมา เก็บลง flash ทั้งก้อน ถ้าแก้โครงสร้างให้เปลี่ยน CONFIG_MAGIC ด้วย
#define CONFIG_MAGIC 0x41433031UL
struct Config {
  uint32_t magic = 0;
  uint32_t version = 0;
  uint8_t periodCount = 0;
  uint8_t breakRule = BREAK_KEEP;
  uint16_t vacancyMin = 3;                   // ไม่เห็นคนนานเท่านี้ (นาที) จึงถือว่าห้องว่าง
  uint16_t startMin[MAX_PERIODS] = {0};      // นาทีนับจากเที่ยงคืน
  uint16_t endMin[MAX_PERIODS] = {0};
  uint8_t cell[7][MAX_PERIODS] = {{0}};      // [0 = อาทิตย์ ... 6 = เสาร์][คาบ]

  bool valid() const { return magic == CONFIG_MAGIC; }
};

struct Input {
  bool timeOk;     // ได้เวลาจากอินเทอร์เน็ตแล้ว
  int dow;         // 0 = อาทิตย์
  int minute;      // นาทีนับจากเที่ยงคืน
  bool occupied;   // ยังถือว่ามีคนอยู่ (รวมเวลาหน่วงแล้ว)
  bool acOn;       // สถานะปัจจุบัน
};

struct Decision {
  bool on;
  const char* reason;
};

inline int periodAt(const Config& c, int minute) {
  for (int i = 0; i < c.periodCount; i++)
    if (minute >= c.startMin[i] && minute < c.endMin[i]) return i;
  return -1;
}

inline CellType cellAt(const Config& c, int dow, int minute) {
  int p = periodAt(c, minute);
  return p < 0 ? CELL_FREE : (CellType)c.cell[dow][p];
}

// เลขประจำช่วงเวลา เปลี่ยนเมื่อขึ้นคาบใหม่หรือออกจากคาบ ใช้ตัดสินว่าคำสั่งมือหมดอายุหรือยัง
inline int segmentKey(const Config& c, int dow, int minute) {
  int p = periodAt(c, minute);
  if (p >= 0) return dow * 100 + p;
  int ended = 0;
  for (int i = 0; i < c.periodCount; i++)
    if (minute >= c.endMin[i]) ended++;
  return dow * 100 + 50 + ended;
}

// ======== กติกาหลัก (โหมดอัตโนมัติ) ========
inline Decision decide(const Config& c, const Input& in) {
  if (!c.valid()) return {in.acOn, "no_config"};
  if (!in.timeOk) return {in.acOn, "no_time"};

  // 1) มีเรียนในห้องนี้ -> เปิด
  if (cellAt(c, in.dow, in.minute) == CELL_CLASS) return {true, "class"};

  // 2) เรียนข้างนอก / พักกินข้าว / ไม่มีเรียน -> ปิด เว้นแต่ยังมีคนอยู่
  if (in.occupied) {
    if (c.breakRule == BREAK_ON) return {true, "people"};
    if (c.breakRule == BREAK_KEEP && in.acOn) return {true, "people"};
  }
  return {false, "off_schedule"};
}

// ---------------- อ่านค่าที่หน้าเว็บส่งมา ----------------
inline int parseHHMM(const char* s) {
  int h, m;
  if (!s || strlen(s) != 5 || sscanf(s, "%2d:%2d", &h, &m) != 2) return -1;
  if (h < 0 || h > 23 || m < 0 || m > 59) return -1;
  return h * 60 + m;
}

// คืน nullptr ถ้าสำเร็จ หรือข้อความบอกสาเหตุ (out จะไม่ถูกแก้ถ้าข้อมูลผิด)
inline const char* parseConfig(const uint8_t* data, size_t len, Config& out) {
  // ชื่อวิชามีไว้ให้หน้าเว็บแสดงเท่านั้น กรองทิ้งเพื่อประหยัดแรม
  JsonDocument filter;
  filter["v"] = filter["rules"] = filter["periods"] = filter["week"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, data, len, DeserializationOption::Filter(filter))) return "bad_json";

  Config c;
  c.version = doc["v"] | 0UL;
  if (c.version == 0) return "bad_version";

  const char* rule = doc["rules"]["break"] | "keep";
  if (!strcmp(rule, "keep")) c.breakRule = BREAK_KEEP;
  else if (!strcmp(rule, "on")) c.breakRule = BREAK_ON;
  else if (!strcmp(rule, "ignore")) c.breakRule = BREAK_IGNORE;
  else return "bad_rule";

  int vac = doc["rules"]["vacancyMin"] | 3;
  if (vac < 1 || vac > 60) return "bad_vacancy";
  c.vacancyMin = vac;

  JsonArray periods = doc["periods"];
  if (periods.size() < 1 || periods.size() > MAX_PERIODS) return "bad_periods";
  c.periodCount = periods.size();
  int prevEnd = 0;
  for (int i = 0; i < c.periodCount; i++) {
    int s = parseHHMM(periods[i][0]), e = parseHHMM(periods[i][1]);
    if (s < 0 || e < 0 || s >= e || s < prevEnd) return "bad_period_time";
    c.startMin[i] = s;
    c.endMin[i] = e;
    prevEnd = e;
  }

  JsonArray week = doc["week"];
  if (week.size() != 7) return "bad_week";
  for (int d = 0; d < 7; d++) {
    const char* row = week[d] | "";  // หนึ่งตัวอักษรต่อหนึ่งคาบ เช่น "cc-ocl"
    if ((int)strlen(row) != c.periodCount) return "bad_week";
    for (int p = 0; p < c.periodCount; p++) {
      switch (row[p]) {
        case 'c': c.cell[d][p] = CELL_CLASS; break;
        case 'o': c.cell[d][p] = CELL_OUTSIDE; break;
        case 'l': c.cell[d][p] = CELL_LUNCH; break;
        case '-': c.cell[d][p] = CELL_FREE; break;
        default: return "bad_week";
      }
    }
  }
  c.magic = CONFIG_MAGIC;
  out = c;
  return nullptr;
}

// ---------------- สมองกลาง: รวมโหมดมือ การนับเวลา และกติกาหลัก ----------------
struct Controller {
  Config cfg;
  bool acOn = false;
  uint8_t tempC = 25;
  Mode mode = MODE_AUTO;
  const char* reason = "boot";
  int people = -1;             // -1 = ยังไม่เคยได้ข้อมูลจากกล้อง
  uint32_t lastVisionMs = 0;
  uint32_t lastSeenMs = 0;
  bool seen = false;
  uint32_t lastOffMs = 0;
  bool hasTurnedOff = false;
  int manualKey = -1;
  uint32_t minOffMs = 180000;

  void begin(bool wasOn, uint32_t now) {
    acOn = wasOn;
    // ไฟดับแล้วกลับมาระหว่างที่แอร์เปิดอยู่: ให้เวลากล้องรายงานก่อน อย่าเพิ่งปิด
    if (wasOn) { seen = true; lastSeenMs = now; }
  }

  bool cameraOnline(uint32_t now) const { return people >= 0 && now - lastVisionMs < 30000; }
  bool occupied(uint32_t now) const { return seen && now - lastSeenMs < cfg.vacancyMin * 60000UL; }

  void onVision(int count, uint32_t now) {
    people = count;
    lastVisionMs = now;
    if (count > 0) { seen = true; lastSeenMs = now; }
  }

  void setPower(bool on, uint32_t now) {
    if (acOn && !on) { lastOffMs = now; hasTurnedOff = true; }
    acOn = on;
  }

  void manual(bool on, bool hold, uint32_t now) {
    mode = hold ? MODE_MANUAL_HOLD : MODE_MANUAL_PERIOD;
    manualKey = -1;  // จะจำคาบปัจจุบันใน tick() ถัดไป
    reason = "manual";
    setPower(on, now);
  }

  // เรียกบ่อย ๆ คืน true ถ้าต้องส่งคำสั่งไปที่แอร์
  bool tick(bool timeOk, int dow, int minute, uint32_t now) {
    if (seen && !occupied(now)) seen = false;  // กัน millis() วนกลับหลัง 49 วัน

    if (mode == MODE_MANUAL_PERIOD && timeOk && cfg.valid()) {
      int key = segmentKey(cfg, dow, minute);
      if (manualKey < 0) manualKey = key;
      else if (manualKey != key) mode = MODE_AUTO;
    }
    if (mode != MODE_AUTO) { reason = "manual"; return false; }

    Decision d = decide(cfg, {timeOk, dow, minute, occupied(now), acOn});
    if (hasTurnedOff && now - lastOffMs >= minOffMs) hasTurnedOff = false;
    if (d.on && !acOn && hasTurnedOff) { reason = "wait_compressor"; return false; }
    reason = d.reason;
    if (d.on == acOn) return false;
    setPower(d.on, now);
    return true;
  }
};
