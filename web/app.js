'use strict';

// ---------------- ค่าตั้ง ----------------
const WSS_PORT = 8084;          // EMQX Cloud Serverless ใช้ 8084
const WSS_PATH = '/mqtt';
const ACK_TIMEOUT_MS = 5000;
const MAX_PERIODS = 12;         // ต้องตรงกับ ac_logic.h
const MAX_CONFIG_BYTES = 6000;  // ต้องน้อยกว่า setBufferSize ใน firmware

const DAYS = ['อาทิตย์', 'จันทร์', 'อังคาร', 'พุธ', 'พฤหัสฯ', 'ศุกร์', 'เสาร์'];
const DAY_ORDER = [1, 2, 3, 4, 5, 6, 0];
const TYPES = { c: 'เรียนในห้องนี้', o: 'เรียนข้างนอก', l: 'พักกินข้าว', '-': 'ไม่มีเรียน' };
const cssOf = t => (t === '-' ? 'f' : t);

// ตารางตัวอย่าง ใช้จนกว่าจะบันทึกตารางจริงครั้งแรก
const SAMPLE = {
  v: 0,
  rules: { break: 'keep', vacancyMin: 3 },
  periods: [['08:30', '09:20'], ['09:20', '10:10'], ['10:10', '11:00'], ['11:00', '11:50'],
            ['11:50', '12:50'], ['12:50', '13:40'], ['13:40', '14:30'], ['14:30', '15:20']],
  // หนึ่งแถวต่อวัน เริ่มจากวันอาทิตย์ หนึ่งตัวอักษรต่อคาบ
  week: ['--------', 'cccclccc', 'ccoclccc', 'cccclooc', 'occclccc', 'cccclcc-', '--------'],
  names: DAYS.map(() => Array(8).fill('')),
};

const REASONS = {
  class: 'มีเรียนในห้องนี้',
  people: 'ไม่ใช่คาบเรียนในห้อง แต่ยังมีคนอยู่',
  off_schedule: 'ไม่ใช่คาบเรียนในห้อง และห้องว่างแล้ว',
  manual: 'สั่งเองจากหน้าเว็บ',
  wait_compressor: 'กำลังรอพักคอมเพรสเซอร์ก่อนเปิดใหม่ (ไม่เกิน 3 นาที)',
  no_time: 'ESP32 ยังไม่ได้เวลาจากอินเทอร์เน็ต',
  no_config: 'ยังไม่มีตารางเรียนใน ESP32 กรุณาบันทึกตารางด้านล่าง',
  boot: 'กำลังเริ่มทำงาน',
};
const MODES = { auto: 'อัตโนมัติ', period: 'สั่งเอง จนจบคาบ', hold: 'สั่งเอง ค้างไว้' };

const $ = id => document.getElementById(id);

// ---------------- สถานะในหน้า ----------------
let client = null;
let base = '';
let brokerOk = false;
let deviceOnline = false;
let cameraOnline = false;
let state = null;
let pending = null;             // คำสั่งที่รอ ESP32 ยืนยัน
let cfg = structuredClone(SAMPLE);
let dirty = false;              // แก้ตารางแล้วยังไม่บันทึก
let gotConfig = false;
let brush = 'c';

// ---------------- เชื่อมต่อ ----------------
function connect(host, user, pass, room) {
  // ใส่ ws:// หรือ wss:// เต็ม ๆ ได้ ถ้าใช้ broker อื่นที่ port/path ไม่เหมือนกัน
  const url = /^wss?:\/\//.test(host) ? host : `wss://${host}:${WSS_PORT}${WSS_PATH}`;
  base = `classroom/${room}/`;
  let everConnected = false;

  client = mqtt.connect(url, {
    username: user,
    password: pass,
    clientId: 'web-' + Math.random().toString(16).slice(2, 12),
    keepalive: 30,
    reconnectPeriod: 2000,
    connectTimeout: 8000,
  });

  client.on('connect', () => {
    everConnected = true;
    brokerOk = true;
    sessionStorage.setItem('pass', pass);
    localStorage.setItem('conn', JSON.stringify({ host, user, room }));
    client.subscribe(['state', 'status', 'config', 'vision', 'vision/status'].map(t => base + t), { qos: 1 });
    $('roomName').textContent = room;
    $('login').hidden = true;
    $('app').hidden = false;
    render();
  });
  client.on('close', () => {
    brokerOk = false;
    if (!everConnected) failLogin('ต่อ broker ไม่ได้ ตรวจที่อยู่ broker และอินเทอร์เน็ต (เครือข่ายโรงเรียนบางแห่งปิด port 8084)');
    render();
  });
  client.on('error', err => {
    // 4, 5 = ชื่อผู้ใช้หรือรหัสผ่านไม่ถูก
    if (err.code === 4 || err.code === 5 || err.code === 134 || err.code === 135) {
      failLogin('ชื่อผู้ใช้หรือรหัสผ่านไม่ถูกต้อง');
    }
  });
  client.on('message', onMessage);
}

function failLogin(message) {
  if (client) client.end(true);
  client = null;
  brokerOk = false;
  sessionStorage.removeItem('pass');
  $('app').hidden = true;
  $('login').hidden = false;
  $('loginBtn').disabled = false;
  // ข้อความแรกบอกสาเหตุตรงกว่า ไม่ให้ event ที่ตามมาเขียนทับ
  if (!$('loginError').textContent) $('loginError').textContent = message;
}

function parse(payload) {
  try { return JSON.parse(payload.toString()); } catch { return null; }
}

function onMessage(topic, payload) {
  switch (topic.slice(base.length)) {
    case 'status':
      deviceOnline = payload.toString() === 'online';
      break;
    case 'vision/status':
      cameraOnline = payload.toString() === 'online';
      break;
    case 'state': {
      const s = parse(payload);
      if (!s) return;
      state = s;
      if (pending && s.cmdId === pending.id) {
        const ms = Math.round(performance.now() - pending.at);
        clearTimeout(pending.timer);
        pending = null;
        $('ack').textContent = `ESP32 ยืนยันแล้วใน ${ms} มิลลิวินาที`;
      }
      break;
    }
    case 'vision': {
      const v = parse(payload);
      if (v && state) state.people = v.people;
      break;
    }
    case 'config': {
      const c = parse(payload);
      if (!c || !Array.isArray(c.week) || !Array.isArray(c.periods)) return;
      gotConfig = true;
      if (dirty) return;  // อย่าทับสิ่งที่กำลังแก้อยู่
      cfg = c;
      cfg.names = DAYS.map((_, d) => c.periods.map((_, p) => c.names?.[d]?.[p] ?? ''));
      renderTable();
      break;
    }
  }
  render();
}

// ---------------- ส่งคำสั่ง ----------------
function send(cmd) {
  const id = Math.random().toString(36).slice(2, 10);
  if (pending) clearTimeout(pending.timer);
  pending = {
    id,
    at: performance.now(),
    timer: setTimeout(() => {
      pending = null;
      $('ack').textContent = 'ESP32 ไม่ตอบกลับ คำสั่งอาจไม่ถึงเครื่อง ลองกดอีกครั้ง';
      render();
    }, ACK_TIMEOUT_MS),
  };
  $('ack').textContent = 'กำลังส่งคำสั่ง';
  client.publish(base + 'cmd', JSON.stringify({ id, ...cmd }), { qos: 1 });
}

// ---------------- ตารางเรียน ----------------
const toMin = s => Number(s.slice(0, 2)) * 60 + Number(s.slice(3, 5));
const toHHMM = m => String(Math.floor(m / 60)).padStart(2, '0') + ':' + String(m % 60).padStart(2, '0');

// เวลาไทยเสมอ แม้เครื่องที่เปิดเว็บจะตั้งเขตเวลาอื่น
function thaiNow() {
  const d = new Date(Date.now() + 7 * 3600e3);
  return { dow: d.getUTCDay(), min: d.getUTCHours() * 60 + d.getUTCMinutes() };
}

function currentCell() {
  const { dow, min } = thaiNow();
  const p = cfg.periods.findIndex(([s, e]) => min >= toMin(s) && min < toMin(e));
  return { dow, p };
}

function touched() {
  dirty = true;
  render();
}

function paint(d, p) {
  cfg.week[d] = cfg.week[d].slice(0, p) + brush + cfg.week[d].slice(p + 1);
  const td = document.querySelector(`td[data-d="${d}"][data-p="${p}"]`);
  td.className = cssOf(brush);
  td.querySelector('button').textContent = TYPES[brush];
  touched();
}

function el(tag, props = {}, ...children) {
  const e = Object.assign(document.createElement(tag), props);
  e.append(...children);
  return e;
}

function renderTable() {
  $('breakRule').value = cfg.rules.break;
  $('vacancy').value = cfg.rules.vacancyMin;

  const headRow = el('tr', {}, el('th', { textContent: 'วัน' }));
  cfg.periods.forEach((times, p) => {
    const th = el('th', {}, `คาบ ${p + 1}`);
    ['เริ่ม', 'จบ'].forEach((word, i) => {
      const input = el('input', { type: 'time', value: times[i], ariaLabel: `คาบ ${p + 1} ${word}` });
      input.addEventListener('input', () => { cfg.periods[p][i] = input.value; touched(); });
      th.append(input);
    });
    headRow.append(th);
  });

  const body = el('tbody');
  for (const d of DAY_ORDER) {
    const tr = el('tr', {}, el('th', { textContent: DAYS[d] }));
    cfg.periods.forEach((_, p) => {
      const type = cfg.week[d][p];
      const button = el('button', { type: 'button', textContent: TYPES[type] });
      const name = el('input', { value: cfg.names[d][p], maxLength: 20, placeholder: 'วิชา', ariaLabel: `ชื่อวิชา ${DAYS[d]} คาบ ${p + 1}` });
      name.addEventListener('input', () => { cfg.names[d][p] = name.value; touched(); });
      const td = el('td', { className: cssOf(type) }, button, name);
      td.dataset.d = d;
      td.dataset.p = p;
      td.addEventListener('click', e => { if (e.target !== name) paint(d, p); });
      tr.append(td);
    });
    body.append(tr);
  }
  $('table').replaceChildren(el('thead', {}, headRow), body);
}

function renderBrushes() {
  $('brushes').replaceChildren(...Object.entries(TYPES).map(([t, label]) => {
    const b = el('button', { type: 'button', className: cssOf(t), textContent: label, role: 'radio', ariaChecked: String(t === brush) });
    b.addEventListener('click', () => { brush = t; renderBrushes(); });
    return b;
  }));
}

function validate() {
  let prev = 0;
  for (let i = 0; i < cfg.periods.length; i++) {
    const [s, e] = cfg.periods[i];
    if (!s || !e) return `คาบ ${i + 1} ยังใส่เวลาไม่ครบ`;
    if (toMin(s) >= toMin(e)) return `คาบ ${i + 1} เวลาจบต้องหลังเวลาเริ่ม`;
    if (toMin(s) < prev) return `คาบ ${i + 1} เริ่มก่อนคาบที่แล้วจบ`;
    prev = toMin(e);
  }
  const v = Number($('vacancy').value);
  if (!Number.isInteger(v) || v < 1 || v > 60) return 'จำนวนนาทีต้องเป็นเลข 1 ถึง 60';
  return '';
}

function save() {
  const problem = validate();
  $('saveError').textContent = problem;
  if (problem) return;
  cfg.rules = { break: $('breakRule').value, vacancyMin: Number($('vacancy').value) };
  // เลขเวอร์ชันใช้เช็กว่า ESP32 ได้ตารางชุดล่าสุดแล้วหรือยัง
  cfg.v = Math.max(Math.floor(Date.now() / 1000), (cfg.v || 0) + 1);
  const payload = JSON.stringify(cfg);
  if (new TextEncoder().encode(payload).length > MAX_CONFIG_BYTES) {
    $('saveError').textContent = 'ตารางใหญ่เกินไป ลองย่อชื่อวิชาให้สั้นลง';
    return;
  }
  client.publish(base + 'config', payload, { qos: 1, retain: true }, err => {
    if (err) { $('saveError').textContent = 'บันทึกไม่สำเร็จ ลองอีกครั้ง'; return; }
    dirty = false;
    gotConfig = true;
    render();
  });
}

// ---------------- แสดงผล ----------------
function light(id, ok, name, offText) {
  $(id).className = ok ? 'ok' : 'bad';
  $(id).textContent = ok ? name : `${name} ${offText}`;
}

function render() {
  const ready = brokerOk && deviceOnline;
  light('sBroker', brokerOk, 'Broker', 'หลุด กำลังต่อใหม่');
  light('sDevice', ready, 'ESP32', 'ออฟไลน์');
  light('sCamera', brokerOk && cameraOnline, 'กล้อง', 'ออฟไลน์');
  document.querySelectorAll('.cmd').forEach(b => { b.disabled = !ready || !state; });
  $('save').disabled = !brokerOk;

  $('statusCard').classList.toggle('on', Boolean(ready && state?.on));
  if (state) {
    $('power').textContent = state.on ? 'แอร์เปิดอยู่' : 'แอร์ปิดอยู่';
    $('reason').textContent = ready ? (REASONS[state.reason] ?? state.reason) : 'ข้อมูลล่าสุดก่อน ESP32 ขาดการเชื่อมต่อ';
    $('temp').textContent = `${state.temp} °C`;
    $('mode').textContent = MODES[state.mode] ?? state.mode;
    document.querySelector('[data-act="auto"]').classList.toggle('active', state.mode === 'auto');
  } else {
    $('reason').textContent = brokerOk ? 'ยังไม่เคยมี ESP32 ต่อเข้ามาที่ห้องนี้' : 'กำลังเชื่อมต่อ';
  }
  $('people').textContent = cameraOnline && state && state.people >= 0 ? `${state.people} คน` : 'ไม่ทราบ';

  const { dow, p } = currentCell();
  const type = p < 0 ? '-' : cfg.week[dow][p];
  $('period').textContent = p < 0 ? 'นอกคาบเรียน' : `คาบ ${p + 1} ${cfg.names[dow][p] || TYPES[type]}`;
  document.querySelectorAll('td.now').forEach(td => td.classList.remove('now'));
  document.querySelector(`td[data-d="${dow}"][data-p="${p}"]`)?.classList.add('now');

  let saved = '';
  if (dirty) saved = 'มีการแก้ไขที่ยังไม่บันทึก';
  else if (!gotConfig) saved = 'นี่คือตารางตัวอย่าง ยังไม่ได้บันทึก';
  else if (state?.cfgError) saved = `ESP32 อ่านตารางไม่ได้ (${state.cfgError})`;
  else if (state && state.cfgVer === cfg.v) saved = 'ESP32 ใช้ตารางนี้อยู่';
  else saved = 'บันทึกแล้ว รอ ESP32 มารับ';
  $('saveState').textContent = saved;
}

// ---------------- ปุ่มต่าง ๆ ----------------
$('loginForm').addEventListener('submit', e => {
  e.preventDefault();
  $('loginError').textContent = '';
  $('loginBtn').disabled = true;
  connect($('fHost').value.trim(), $('fUser').value.trim(), $('fPass').value, $('fRoom').value.trim());
});
$('logout').addEventListener('click', () => {
  sessionStorage.removeItem('pass');
  if (client) client.end(true);
  location.reload();
});
document.querySelectorAll('[data-act]').forEach(b => b.addEventListener('click', () => {
  const act = b.dataset.act;
  send(act === 'auto' ? { act } : { act, hold: $('hold').value });
}));
const changeTemp = by => {
  const t = state.temp + by;
  if (t < 16 || t > 30) return;
  state.temp = t;  // กดรัว ๆ ได้ ค่าจริงจะมาทับเมื่อ ESP32 ตอบ
  send({ act: 'temp', temp: t });
  render();
};
$('tDown').addEventListener('click', () => changeTemp(-1));
$('tUp').addEventListener('click', () => changeTemp(1));
$('save').addEventListener('click', save);
$('breakRule').addEventListener('change', touched);
$('vacancy').addEventListener('input', touched);
$('addPeriod').addEventListener('click', () => {
  if (cfg.periods.length >= MAX_PERIODS) return;
  const start = cfg.periods.length ? toMin(cfg.periods.at(-1)[1]) : 8 * 60 + 30;
  cfg.periods.push([toHHMM(Math.min(start, 1438)), toHHMM(Math.min(start + 50, 1439))]);
  cfg.week = cfg.week.map(row => row + '-');
  cfg.names.forEach(row => row.push(''));
  renderTable();
  touched();
});
$('delPeriod').addEventListener('click', () => {
  if (cfg.periods.length <= 1) return;
  cfg.periods.pop();
  cfg.week = cfg.week.map(row => row.slice(0, -1));
  cfg.names.forEach(row => row.pop());
  renderTable();
  touched();
});

// ---------------- เริ่มทำงาน ----------------
renderBrushes();
renderTable();
setInterval(render, 15000);  // ให้ไฮไลต์คาบปัจจุบันเลื่อนตามเวลา

const conn = JSON.parse(localStorage.getItem('conn') || 'null');
if (conn) {
  $('fHost').value = conn.host;
  $('fUser').value = conn.user;
  $('fRoom').value = conn.room;
  const pass = sessionStorage.getItem('pass');
  if (pass) connect(conn.host, conn.user, pass, conn.room);
}
