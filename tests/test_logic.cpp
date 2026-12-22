// ทดสอบกติกาใน ac_logic.h บนคอมพิวเตอร์ (ไม่ต้องมีบอร์ด) วิธีรันอยู่ใน README
#include "../firmware/SmartClassroomAC/ac_logic.h"
#include <string>

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); failed++; } } while (0)

static const uint32_t MIN = 60000;
static const int MON = 1;
static int at(int h, int m) { return h * 60 + m; }

// จันทร์: 08:30 เรียน | 09:30 ข้างนอก | 10:30 เรียน | 12:00 พัก | 13:00 เรียน
static std::string json(const char* rule) {
  return std::string("{\"v\":7,\"rules\":{\"break\":\"") + rule +
    "\",\"vacancyMin\":3},\"periods\":[[\"08:30\",\"09:30\"],[\"09:30\",\"10:30\"],[\"10:30\",\"12:00\"],"
    "[\"12:00\",\"13:00\"],[\"13:00\",\"14:00\"]],"
    "\"week\":[\"-----\",\"coclc\",\"-----\",\"-----\",\"-----\",\"-----\",\"-----\"],\"names\":[[\"คณิต\"]]}";
}
static const char* load(Config& c, const std::string& s) {
  return parseConfig((const uint8_t*)s.data(), s.size(), c);
}
static Controller make(const char* rule = "keep") {
  Controller k;
  CHECK(load(k.cfg, json(rule)) == nullptr);
  return k;
}

int main() {
  { // มีเรียนในห้อง -> เปิด แม้ยังไม่เห็นคน
    Controller k = make();
    CHECK(!k.tick(true, MON, at(8, 29), 0));
    CHECK(k.tick(true, MON, at(8, 30), MIN) && k.acOn);
  }
  { // คาบข้างนอก: ยังมีคน -> เปิดต่อ, คนออกครบ 3 นาที -> ปิด, คนกลับมา -> ไม่เปิดใหม่
    Controller k = make();
    k.tick(true, MON, at(9, 29), 0);
    k.onVision(5, 1 * MIN);
    k.tick(true, MON, at(9, 30), 1 * MIN);
    CHECK(k.acOn && !strcmp(k.reason, "people"));
    k.onVision(0, 2 * MIN);
    k.tick(true, MON, at(9, 32), 3 * MIN);
    CHECK(k.acOn);
    CHECK(k.tick(true, MON, at(9, 34), 4 * MIN) && !k.acOn);
    k.onVision(2, 10 * MIN);
    CHECK(!k.tick(true, MON, at(9, 45), 10 * MIN) && !k.acOn);
  }
  { // พักกินข้าว ห้องว่างแล้ว -> ปิดทันที
    Controller k = make();
    k.tick(true, MON, at(11, 59), 0);
    CHECK(k.acOn);
    CHECK(k.tick(true, MON, at(12, 0), MIN) && !k.acOn);
  }
  { // กติกาแบบ "on" และ "ignore"
    Controller k = make("on");
    k.onVision(1, 0);
    CHECK(k.tick(true, MON, at(12, 30), 1) && k.acOn);
    Controller g = make("ignore");
    g.tick(true, MON, at(11, 59), 0);
    g.onVision(9, 1);
    CHECK(g.tick(true, MON, at(12, 0), 2) && !g.acOn);
  }
  { // กดมือ: อยู่จนจบคาบแล้วกลับเป็นอัตโนมัติ / แบบค้างไว้ไม่กลับเอง
    Controller k = make();
    k.tick(true, MON, at(8, 40), 0);
    k.manual(false, false, 1);
    k.tick(true, MON, at(8, 41), 2);
    CHECK(!k.acOn && k.mode == MODE_MANUAL_PERIOD);
    k.tick(true, MON, at(9, 30), 50 * MIN);
    CHECK(k.mode == MODE_AUTO && !k.acOn);
    k.manual(false, true, 51 * MIN);
    k.tick(true, MON, at(10, 30), 110 * MIN);
    CHECK(k.mode == MODE_MANUAL_HOLD && !k.acOn);
  }
  { // อัตโนมัติรอ 3 นาทีหลังปิด ก่อนเปิดใหม่
    Controller k = make();
    k.tick(true, MON, at(8, 40), 0);
    k.manual(false, false, 0);
    k.mode = MODE_AUTO;
    k.tick(true, MON, at(8, 41), 1 * MIN);
    CHECK(!k.acOn && !strcmp(k.reason, "wait_compressor"));
    CHECK(k.tick(true, MON, at(8, 43), 3 * MIN) && k.acOn);
  }
  { // ยังไม่มีเวลา / ไม่มีตาราง -> คงสถานะเดิม
    Controller k = make();
    k.begin(true, 0);
    CHECK(!k.tick(false, 0, 0, 0) && k.acOn);
    Controller n;
    CHECK(!n.tick(true, MON, at(9, 0), 0) && !strcmp(n.reason, "no_config"));
  }
  { // บูตใหม่ช่วงพักขณะแอร์เปิดอยู่ -> รอกล้องก่อน แล้วค่อยปิดถ้าไม่มีคน
    Controller k = make();
    k.begin(true, 0);
    k.tick(true, MON, at(12, 10), 1000);
    CHECK(k.acOn);
    CHECK(k.tick(true, MON, at(12, 13), 3 * MIN) && !k.acOn);
  }
  { // ข้อมูลผิดต้องไม่ทับตารางเดิม
    Controller k = make();
    CHECK(load(k.cfg, "{") != nullptr);
    CHECK(load(k.cfg, json("xxx")) != nullptr);
    std::string s = json("keep");
    s.replace(s.find("coclc"), 5, "cocl");
    CHECK(load(k.cfg, s) != nullptr);
    s = json("keep");
    s.replace(s.find("09:30"), 5, "11:30");
    CHECK(load(k.cfg, s) != nullptr);
    CHECK(k.cfg.version == 7 && k.cfg.periodCount == 5);
  }
  printf(failed ? "%d FAILED\n" : "ALL PASSED\n", failed);
  return failed != 0;
}
