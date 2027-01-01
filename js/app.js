'use strict';
/* 介面:把 Machine 的狀態畫到頁面上。模擬邏輯都在 machine.js / cpu.js / periph.js。 */
const $ = id => document.getElementById(id);
const hx = (v, n = 8) => (v >>> 0).toString(16).padStart(n, '0');
const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; };

const m = new Machine();
let fw = null;                 // { name, format, symbols, funcs, objects, mapping, handle }
let running = false, until = null, cont = false, last = 0, startCycles = 0, rate = 0;
let prevMem = { base: -1, bytes: [] };
let lines = [], lineIndex = new Map(), listing = 'flash', shownPc = -1;

// ------------------------------------------------------------------ 符號
function symAt(addr) {
  if (!fw) return '';
  let lo = 0, hi = fw.funcs.length - 1, f = null;
  while (lo <= hi) { const mid = (lo + hi) >> 1; if (fw.funcs[mid].addr <= addr) { f = fw.funcs[mid]; lo = mid + 1; } else hi = mid - 1; }
  if (!f || addr >= f.addr + Math.max(f.size, 2)) return '';
  return addr === f.addr ? f.name : `${f.name}+0x${(addr - f.addr).toString(16)}`;
}
function resolve(text) {
  text = text.trim();
  if (fw) { const s = fw.symbols.find(x => x.name === text); if (s) return s.addr; }
  return /^(0x)?[0-9a-f]{1,8}$/i.test(text) ? parseInt(text, 16) >>> 0 : null;
}

// ------------------------------------------------------------------ 載入
async function loadBuffer(buf, name, handle) {
  pause();
  try {
    const img = Loader.load(buf, name);
    const old = fw;
    m.load(img.segments);
    const byAddr = (a, b) => a.addr - b.addr;
    const funcs = [], seen = new Set();
    for (const s of img.symbols.filter(s => s.type === 'func').sort(byAddr)) if (!seen.has(s.addr)) { seen.add(s.addr); funcs.push(s); }
    fw = { name, format: img.format, symbols: img.symbols, funcs, objects: img.symbols.filter(s => s.type === 'object' && s.addr >= MAP.SRAM).sort((a, b) => a.name.localeCompare(b.name)), mapping: img.mapping || [], handle };
    // 位於函式開頭的中斷點依名稱保留,其餘位址在重新編譯後已無意義
    const keep = old ? [...m.breakpoints].map(a => old.funcs.find(f => f.addr === a)).filter(Boolean).map(f => funcs.find(g => g.name === f.name)).filter(Boolean) : [];
    m.breakpoints = new Set(keep.map(f => f.addr));
    m.watchpoints = [];
    $('symList').replaceChildren(...funcs.map(f => { const o = el('option'); o.value = f.name; return o; }));
    $('fwName').textContent = `${name} (${img.format},${img.segments.reduce((a, s) => a + s.data.length, 0).toLocaleString()} bytes)`;
    $('btnReload').disabled = !handle;
    resetUi();
    buildListing('flash');
    buildVars();
    setState('已載入', 'stop');
    notice();
    refresh(true);
  } catch (e) {
    notice(`無法載入 ${name}:${e.message}`, true);
  }
}
function resetUi() {
  clearUart(); snapshot = {}; prevMem.base = -1; startCycles = 0; shownPc = -1; rate = 0; cont = false;
  $('log').replaceChildren(); renderLog();
}
async function openFile() {
  if (window.showOpenFilePicker) {
    let h;
    try { [h] = await showOpenFilePicker({ types: [{ description: '韌體', accept: { 'application/octet-stream': ['.elf', '.axf', '.hex', '.ihex', '.bin'] } }] }); }
    catch (e) { if (e.name === 'AbortError') return; $('file').click(); return; }
    await loadHandle(h);
  } else $('file').click();
}
async function loadHandle(h) {
  try { const f = await h.getFile(); await loadBuffer(await f.arrayBuffer(), f.name, h); }
  catch (e) { notice(`讀取檔案失敗:${e.message}`, true); }
}

// ------------------------------------------------------------------ 執行控制
function setState(text, cls) { $('state').textContent = text; $('state').className = 'pill ' + (cls || ''); }
function notice(text, bad) { $('notice').hidden = !text; $('notice').className = bad ? 'bad' : ''; $('notice').firstElementChild.textContent = text || ''; }
function updateButtons() {
  for (const b of ['btnRun', 'btnReset']) $(b).disabled = !fw;
  for (const b of ['btnStep', 'btnOver']) $(b).disabled = !fw || running;
  $('btnOut').disabled = !fw || running || !m.cpu.calls.length;
  $('btnRun').textContent = running ? '暫停' : '執行';
}
function start(cond) {
  if (!fw || running) return;
  running = true; until = cond || null; cont = false; last = performance.now(); startCycles = m.now; rate = 0;
  remember();
  notice(); setState('執行中', 'run'); updateButtons(); drawCode(); renderCalls();
  schedule();
}
const schedule = () => document.hidden ? setTimeout(frame, 16) : requestAnimationFrame(frame);
function pause(reason) {
  if (!running) return;
  running = false;
  stopped(reason || { kind: 'pause', text: '' });
}
function stopped(r) {
  const bad = r && (r.kind === 'fault' || r.kind === 'lockup');
  setState(bad ? (r.kind === 'fault' ? 'HardFault' : 'Lockup') : m.cpu.sleeping ? '暫停(休眠中)' : '已暫停', bad ? 'bad' : 'stop');
  const f = m.cpu.lastFault;
  notice(r && r.text + (bad && f ? `,發生於 ${symAt(f.pc) || '0x' + hx(f.pc)}` : ''), bad);
  refresh(true);
}
function frame() {
  if (!running) return;
  const now = performance.now(), dt = Math.min(0.1, (now - last) / 1000), speed = +$('speed').value;
  last = now;
  const from = m.now, goal = speed ? from + m.rcc.hclk * dt * speed : Infinity;
  let r = null;
  while (m.now < goal && performance.now() - now < 13) {
    r = m.run(Math.max(1, Math.min(200000, goal - m.now)), until, cont);
    cont = true;
    if (r) break;
  }
  if (dt > 0) rate = rate * 0.9 + (m.now - from) / m.rcc.hclk / dt * 0.1;
  flushUart();
  if (r) pause(r); else { refresh(false); schedule(); }
}
function stepBy(fn) {
  if (!fw || running) return;
  startCycles = m.now; remember(); notice();
  fn();
}
const step = () => stepBy(() => { const r = m.stepOne(); flushUart(); stopped(r); });
function stepOver() {
  if (!fw || running) return;
  const pc = m.cpu.r[15], op = m.peek(pc, 2), d = op === null ? {} : disasm(op, m.peek(pc + 2, 2) || 0, pc);
  if (m.cpu.sleeping || (!d.call && !/^blx/.test(d.text || ''))) { step(); return; }
  const sp = m.cpu.r[13], next = pc + d.size;
  start(a => a === next && m.cpu.r[13] >= sp);
}
function stepOut() {
  const c = m.cpu.calls[m.cpu.calls.length - 1];
  if (c) start(a => a === c.ret && m.cpu.r[13] >= c.sp);
}
function reset() {
  if (!fw) return;
  pause(); m.reset(); resetUi(); notice(); setState('已重置', 'stop'); refresh(true);
}

// ------------------------------------------------------------------ 反組譯
function buildListing(which) {
  listing = which; lines = []; lineIndex = new Map();
  const mem = which === 'sram' ? m.sram : m.flash, base = which === 'sram' ? MAP.SRAM : MAP.FLASH;
  const h = mem[2];
  let end = h.length;
  const blank = which === 'sram' ? 0 : 0xFFFF;
  while (end > 0 && h[end - 1] === blank) end--;
  end = Math.min(h.length, end + 2);
  const data = new Uint8Array(end + 4);                    // 1 = 資料而非指令
  const inThis = a => a >= base && a < base + end * 2;
  if (fw.mapping.length && which === 'flash') {
    const mp = fw.mapping.filter(x => inThis(x.addr));
    mp.forEach((x, i) => { if (x.data) data.fill(1, (x.addr - base) >> 1, i + 1 < mp.length ? (mp[i + 1].addr - base) >> 1 : end); });
  } else if (which === 'flash') {
    data.fill(1, 0, 96);                                   // 沒有符號時:向量表 + 被 LDR literal 參照的字組
    for (let i = 96; i < end; i++) {
      if (data[i]) continue;
      const d = disasm(h[i], h[i + 1] || 0, base + i * 2);
      if (d.literal && !d.isAdr && inThis(d.literal)) data.fill(1, (d.literal - base) >> 1, ((d.literal - base) >> 1) + 2);
      if (d.size === 4) i++;
    }
  }
  const labels = new Map(fw.funcs.map(f => [f.addr, f.name]));
  for (let i = 0; i < end;) {
    const addr = base + i * 2, name = labels.get(addr);
    if (name) lines.push({ label: name, addr });
    lineIndex.set(addr, lines.length);
    let size = 2;
    if (data[i]) { if (!(i & 1) && data[i + 1]) size = 4; } else if (!data[i + 1]) size = disasm(h[i], h[i + 1] || 0, addr).size;
    lines.push({ addr, size, data: data[i] });
    i += size / 2;
  }
  $('codeSpace').style.height = lines.length * 21 + 'px';
  drawCode();
}
function drawCode() {
  const box = $('code'), first = Math.max(0, Math.floor(box.scrollTop / 21) - 4), n = Math.ceil(box.clientHeight / 21) + 10;
  const rows = $('codeRows'), pc = m.cpu.r[15], out = [];
  for (const l of lines.slice(first, first + n)) {
    if (l.label) { out.push(el('div', 'ln label', l.label + ':')); continue; }
    const a = l.addr, h1 = m.peek(a, 2), h2 = l.size === 4 ? m.peek(a + 2, 2) : 0;
    const row = el('div', 'ln' + (l.data ? ' data' : '') + (m.breakpoints.has(a) ? ' on' : '') + (fw && !running && a === pc ? ' pc' : ''));
    const b = el('button', 'bp'); b.dataset.a = a; b.tabIndex = -1; b.setAttribute('aria-label', `切換中斷點 ${hx(a)}`);
    let mn, op, cm = '';
    if (l.data) {
      const v = l.size === 4 ? m.peek(a, 4) : h1;
      mn = l.size === 4 ? '.word' : '.short'; op = '0x' + hx(v, l.size * 2); cm = l.size === 4 ? symAt(v & ~1) : '';
    } else {
      const d = disasm(h1, m.peek(a + 2, 2) || 0, a), sp = d.text.indexOf(' ');
      mn = sp < 0 ? d.text : d.text.slice(0, sp); op = sp < 0 ? '' : d.text.slice(sp + 1);
      if (d.target !== undefined) cm = symAt(d.target);
      else if (d.literal && !d.isAdr) { const v = m.peek(d.literal, 4); if (v !== null) { const o = fw && fw.objects.find(x => x.addr === v); cm = '= 0x' + hx(v) + (o ? ` ${o.name}` : symAt(v & ~1) ? ` ${symAt(v & ~1)}` : ''); } }
    }
    row.append(b, el('span', 'ad', hx(a)), el('span', 'by', hx(h1, 4) + (l.size === 4 ? ' ' + hx(h2, 4) : '')), el('span', 'mn', mn), el('span', 'op', op), el('span', 'cm', cm && '; ' + cm));
    out.push(row);
  }
  rows.style.transform = `translateY(${first * 21}px)`;
  rows.replaceChildren(...out);
}
function reveal(addr, center) {
  const inRam = addr >= MAP.SRAM && addr < MAP.SRAM + MAP.SRAM_SIZE;
  if (addr < MAP.FLASH_SIZE) addr += MAP.FLASH;
  const want = inRam ? 'sram' : 'flash';
  if (want !== listing || inRam || m.codeChanged) { buildListing(want); m.codeChanged = false; }
  const i = lineIndex.get(addr & ~1) ?? lineIndex.get((addr & ~1) - 2);
  if (i === undefined) return false;
  const box = $('code'), y = i * 21;
  if (center || y < box.scrollTop + 21 || y > box.scrollTop + box.clientHeight - 63) box.scrollTop = y - box.clientHeight / 3;
  drawCode();
  return true;
}
function toggleBp(a) { if (!m.breakpoints.delete(a)) m.breakpoints.add(a); drawCode(); renderBps(); }

// ------------------------------------------------------------------ 右側面板
function regValues() {
  const c = m.cpu, o = {};
  for (let i = 0; i < 13; i++) o['R' + i] = hx(c.r[i]);
  o.MSP = hx(c.msp); o.PSP = hx(c.psp); o.LR = hx(c.r[14]); o.PC = hx(c.r[15]);
  o['旗標'] = 'NZCV'.split('').map(f => c[f] ? f : f.toLowerCase()).join(' ');
  o.PRIMASK = String(c.primask);
  o['模式'] = c.ipsr ? `Handler:${excName(c.ipsr)}` : `Thread(${c.spsel ? 'PSP' : 'MSP'})`;
  return o;
}
let snapshot = {};
function remember() { snapshot = regValues(); }
function renderRegs() {
  const v = regValues();
  $('regs').replaceChildren(...Object.entries(v).map(([k, x]) => {
    const d = el('div', (k === '模式' ? 'wide ' : '') + (!running && snapshot[k] !== undefined && snapshot[k] !== x ? 'chg' : ''));
    d.append(el('b', '', k), el('span', '', x));
    return d;
  }));
}
function goButton(addr, text) { const b = el('button', 'go', text); b.title = text; b.onclick = () => reveal(addr, true); return b; }
function renderCalls() {
  const items = [], c = m.cpu;
  const add = (a, note) => { const li = el('li'); li.append(goButton(a, `${symAt(a) || '0x' + hx(a)}${note}`)); items.push(li); };
  if (running) items.push(el('li', 'empty', '執行中,暫停後顯示。'));
  else if (fw) {
    add(c.r[15], '');
    for (let i = c.calls.length - 1; i >= 0 && items.length < 14; i--) add(c.calls[i].ret, c.calls[i].exc ? `  ← ${excName(c.calls[i].exc)}` : '');
  }
  $('calls').replaceChildren(...items);
}
function renderBps() {
  const items = [];
  const add = (addr, text, remove) => {
    const li = el('li'), x = el('button', 'small', '移除');
    x.onclick = remove; li.append(goButton(addr, text), x); items.push(li);
  };
  for (const a of m.breakpoints) add(a, `${hx(a)} ${symAt(a)}`, () => toggleBp(a));
  for (const w of m.watchpoints) add(w.addr, `寫入 ${w.name || hx(w.addr)}`, () => { m.watchpoints = m.watchpoints.filter(x => x !== w); renderBps(); renderVars(); });
  if (!items.length) items.push(el('li', 'empty', '點反組譯左側的空白處可設定中斷點。'));
  $('bps').replaceChildren(...items);
}

// ------------------------------------------------------------------ 開發板
const PORTS = [[0, 'A', 16], [1, 'B', 16], [2, 'C', 16]], pinEls = [];
for (const [pi, n, cnt] of PORTS) {
  const box = el('div', 'port'); box.append(el('h3', '', 'GPIO' + n));
  for (let p = 0; p < cnt; p++) {
    const b = el('button', 'pin'), t = el('span', '', n + p), s = el('small', '', '-');
    b.append(t, s);
    b.onclick = () => { const e = m.gpio[pi].ext[p]; m.setPin(pi, p, e === null ? 1 : e === 1 ? 0 : null); renderBoard(); };
    pinEls.push({ pi, p, n, b, s, key: '' }); box.append(b);
  }
  $('pins').append(box);
}
function renderBoard() {
  for (const q of pinEls) {
    const g = m.gpio[q.pi], mode = g.mode(q.p), ext = g.ext[q.p], t = mode === 2 ? m.timerPin(q.pi, q.p) : null, lv = g.level(q.p);
    const text = mode === 3 ? '類比' : t && t.pwm ? Math.round(t.duty * 100) + '%' : mode === 2 && !t ? 'AF' + g.af(q.p) : (mode === 1 ? '出' : '入') + (lv === null ? '–' : lv);
    const cls = 'pin' + (lv === 1 && mode !== 3 ? ' hi' : '') + (ext !== null ? ' ext' : ''), key = text + cls;
    if (key === q.key) continue;
    q.key = key; q.s.textContent = text; q.b.className = cls;
    q.b.title = `P${q.n}${q.p}:${['輸入', '輸出', `複用功能 AF${g.af(q.p)}`, '類比'][mode]};外部:${ext === null ? '浮接' : ext}` + (t && t.pwm ? `;${t.timer}_CH${t.ch} ${t.freq.toFixed(1)} Hz` : '');
  }
  const t5 = m.gpio[0].level(5) === 1 ? 1 : 0;
  $('led').style.setProperty('--on', t5);
  const ch = [];
  for (let i = 0; i < 16; i++) { const [g, p] = i < 8 ? [0, i] : i < 10 ? [1, i - 8] : [2, i - 10]; if (m.gpio[g].mode(p) === 3) ch.push([i, 'ABC'[g] + p]); }
  const key = ch.map(x => x[0]).join();
  if ($('adc').dataset.key !== key) {
    $('adc').dataset.key = key;
    $('adc').replaceChildren(...ch.map(([i, name]) => {
      const l = el('label'), r = el('input'), v = el('span', 'mono', m.adcIn[i].toFixed(2) + ' V');
      Object.assign(r, { type: 'range', min: 0, max: 3.3, step: 0.01, value: m.adcIn[i] });
      r.oninput = () => { m.adcIn[i] = +r.value; v.textContent = (+r.value).toFixed(2) + ' V'; };
      l.append(el('span', '', `P${name} IN${i}`), r, v);
      return l;
    }));
  }
}
const b1 = d => { if (b1.down === d) return; b1.down = d; $('b1').classList.toggle('down', d); m.setPin(2, 13, d ? 0 : 1); renderBoard(); };
b1.down = false;
$('b1').onpointerdown = e => { $('b1').setPointerCapture(e.pointerId); b1(true); };
$('b1').onpointerup = $('b1').onpointercancel = $('b1').onblur = () => b1(false);
$('b1').onkeydown = e => { if (e.key === ' ' || e.key === 'Enter') { e.preventDefault(); b1(true); } };
$('b1').onkeyup = () => b1(false);

// ------------------------------------------------------------------ 序列埠
const uart = { USART1: { text: '', dec: new TextDecoder() }, USART2: { text: '', dec: new TextDecoder() } };
let uartDirty = false, uartShown = '';
function clearUart() { for (const u of Object.values(uart)) { u.text = ''; u.dec = new TextDecoder(); } uartDirty = true; flushUart(); }
m.hooks.uart = (n, b) => {
  const u = uart[n];
  u.text += u.dec.decode(Uint8Array.of(b), { stream: true }).replace('\r', '');
  if (u.text.length > 200000) u.text = u.text.slice(-150000);
  uartDirty = true;
};
m.hooks.semihost = bytes => { uart.USART2.text += new TextDecoder().decode(Uint8Array.from(bytes)).replace(/\r/g, ''); uartDirty = true; };
function flushUart() {
  const n = $('uartSel').value, t = uart[n].text;
  if (uartDirty && t !== uartShown) {
    const o = $('uartOut'), stick = o.scrollTop + o.clientHeight >= o.scrollHeight - 30;
    if (uartShown && t.startsWith(uartShown)) o.append(t.slice(uartShown.length)); else o.textContent = t;
    uartShown = t;
    if (stick) o.scrollTop = o.scrollHeight;
  }
  uartDirty = false;
  const b = m[n.toLowerCase()].baud;
  $('uartInfo').textContent = (b ? `實際鮑率 ${Math.round(b).toLocaleString()}` : '尚未設定鮑率') + (n === 'USART2' ? ',同時顯示 semihosting 輸出' : '');
}
$('uartForm').onsubmit = e => {
  e.preventDefault();
  m.sendUart($('uartSel').value, new TextEncoder().encode($('uartIn').value + $('uartEol').value));
  $('uartIn').value = '';
  if (!running) notice('資料已排入接收佇列,按「執行」後韌體才會收到。');
};
$('uartSel').onchange = () => { uartDirty = true; flushUart(); };
$('uartClear').onclick = () => { uart[$('uartSel').value].text = ''; uartDirty = true; flushUart(); };

// ------------------------------------------------------------------ 變數 / 記憶體 / 周邊 / 診斷
let varRows = [];
function buildVars() {
  varRows = [];
  const f = $('varFilter').value.toLowerCase();
  const list = fw ? fw.objects.filter(o => o.name.toLowerCase().includes(f)).slice(0, 300) : [];
  $('vars').replaceChildren(...list.map(o => {
    const tr = el('tr'), h = el('td'), d = el('td'), c = el('td'), b = el('button', 'small');
    b.onclick = () => {
      const i = m.watchpoints.findIndex(w => w.addr === o.addr);
      if (i >= 0) m.watchpoints.splice(i, 1); else m.watchpoints.push({ addr: o.addr, size: Math.max(1, o.size), w: true, r: false, name: o.name });
      renderVars(); renderBps();
    };
    c.append(b);
    tr.append(el('td', '', o.name), el('td', 'dim', hx(o.addr)), el('td', 'dim', String(o.size)), h, d, c);
    varRows.push({ o, h, d, b });
    return tr;
  }));
  renderVars();
}
function renderVars() {
  for (const { o, h, d, b } of varRows) {
    let a, c = '';
    if (o.size === 1 || o.size === 2 || o.size === 4) {
      const v = m.peek(o.addr, o.size), s = (v << (32 - o.size * 8)) >> (32 - o.size * 8);
      a = '0x' + hx(v, o.size * 2); c = s < 0 ? `${v} / ${s}` : String(v);
    } else {
      a = Array.from({ length: Math.min(16, o.size) }, (_, i) => hx(m.peek(o.addr + i, 1) || 0, 2)).join(' ') + (o.size > 16 ? ' …' : '');
    }
    if (h.textContent !== a) h.textContent = a;
    if (d.textContent !== c) d.textContent = c;
    b.textContent = m.watchpoints.some(w => w.addr === o.addr) ? '取消監看' : '寫入時暫停';
  }
}
function memBase() { const a = resolve($('memAddr').value); return a === null ? null : (a & ~15) >>> 0; }
function renderMem() {
  if ($('mem').querySelector('input')) return;
  const base = memBase(), out = [];
  if (base === null) { $('mem').textContent = '請輸入十六進位位址或符號名稱。'; return; }
  const bytes = [];
  for (let r = 0; r < 32; r++) {
    const a = (base + r * 16) >>> 0;
    out.push(el('span', 'a', hx(a) + '  '));
    let asc = '';
    for (let i = 0; i < 16; i++) {
      const v = m.peek(a + i, 1), k = r * 16 + i;
      bytes.push(v);
      const c = el('i', !running && prevMem.base === base && prevMem.bytes[k] !== v ? 'chg' : '', v === null ? '--' : hx(v, 2));
      c.dataset.a = a + i;
      out.push(c, i === 7 ? '  ' : ' ');
      asc += v >= 32 && v < 127 ? String.fromCharCode(v) : '.';
    }
    out.push(' ' + asc + '\n');
  }
  $('mem').replaceChildren(...out);
  if (prevMem.base !== base || !running) prevMem = { base, bytes };
}
$('mem').ondblclick = e => {
  const a = +e.target.dataset.a;
  if (running || !(a >= MAP.SRAM && a < MAP.SRAM + MAP.SRAM_SIZE)) return;
  const inp = el('input', 'mono'); inp.value = e.target.textContent; inp.maxLength = 2;
  e.target.replaceWith(inp); inp.select();
  let done = false;
  const finish = ok => {
    if (done) return; done = true;
    if (ok && /^[0-9a-f]{1,2}$/i.test(inp.value)) m.sram[1][a - MAP.SRAM] = parseInt(inp.value, 16);
    inp.remove(); refresh(true);
  };
  inp.onkeydown = k => { if (k.key === 'Enter') finish(true); if (k.key === 'Escape') finish(false); k.stopPropagation(); };
  inp.onblur = () => finish(true);
};
for (const p of m.list) if (p.regs) { const o = el('option', '', p.name === 'PPB' ? 'SysTick / NVIC / SCB' : p.name); o.value = p.name; $('perSel').append(o); }
function renderPer() {
  const p = m.list.find(x => x.name === $('perSel').value);
  const on = !p.gate || m.rcc.enabled(p.gate[0], p.gate[1]);
  $('perInfo').textContent = `基底位址 0x${hx(p.base)},時脈${on ? '已開啟' : '未開啟'}`;
  $('per').replaceChildren(...Object.entries(p.regs).map(([n, off]) => {
    const v = p.read(off, true) >>> 0, tr = el('tr');
    tr.append(el('td', '', n), el('td', 'dim', hx(p.base + off)), el('td', '', '0x' + hx(v)), el('td', 'dim', v.toString(2).padStart(32, '0').replace(/(.{8})(?=.)/g, '$1 ')));
    return tr;
  }));
}
let logKey = '';
function renderLog() {
  const list = [...m.logs.values()], key = list.length + ':' + list.reduce((a, l) => a + l.count, 0);
  if (key === logKey && $('log').children.length) return;
  logKey = key;
  $('logCount').hidden = !list.length; $('logCount').textContent = list.length;
  $('log').replaceChildren(...(list.length ? list.map(l => {
    const li = el('li'), msg = el('span', l.level, l.msg);
    const where = el('button', 'small', symAt(l.pc) || '0x' + hx(l.pc));
    where.onclick = () => reveal(l.pc, true);
    li.append(el('span', 'mono dim', (l.time * 1000).toFixed(3) + ' ms'), msg, where);
    if (l.count > 1) msg.textContent += `(共 ${l.count} 次)`;
    return li;
  }) : [el('li', 'empty', '目前沒有問題。韌體若存取未開時脈的周邊、設定有誤或使用未支援的功能,會列在這裡。')]));
}

// ------------------------------------------------------------------ 畫面更新
let tab = 'uart';
function refresh(full) {
  const c = m.cpu;
  const f = m.rcc.hclk / 1e6;
  $('stats').textContent = !fw ? '' : `${m.rcc.source} ${+f.toFixed(3)} MHz  ${(m.time * 1000).toFixed(3)} ms  ` +
    (running ? `${rate >= 0.1 ? rate.toFixed(2) : rate.toPrecision(1)}×` : `${m.now.toLocaleString()} 週期 (+${Math.max(0, m.now - startCycles).toLocaleString()})`);
  renderRegs(); renderBoard(); renderLog();
  if (tab === 'vars') renderVars();
  if (tab === 'mem') renderMem();
  if (tab === 'per') renderPer();
  if (full) {
    renderCalls(); renderBps(); updateButtons();
    if (fw && c.r[15] !== shownPc) { shownPc = c.r[15]; reveal(c.r[15]); } else if (fw) drawCode();
    flushUart();
  }
}
for (const b of document.querySelectorAll('.tabs button')) b.onclick = () => {
  tab = b.dataset.tab;
  for (const x of document.querySelectorAll('.tabs button')) { x.setAttribute('aria-selected', x === b); $('tab-' + x.dataset.tab).hidden = x !== b; }
  refresh(false);
};

// ------------------------------------------------------------------ 事件
$('btnOpen').onclick = openFile;
$('btnReload').onclick = () => fw && fw.handle && loadHandle(fw.handle);
$('btnDemo').onclick = () => loadBuffer(Uint8Array.from(atob(DEMO_ELF), c => c.charCodeAt(0)).buffer, 'demo.elf');
$('file').onchange = async e => { const f = e.target.files[0]; if (f) await loadBuffer(await f.arrayBuffer(), f.name); e.target.value = ''; };
$('btnRun').onclick = () => running ? pause() : start();
$('btnStep').onclick = step; $('btnOver').onclick = stepOver; $('btnOut').onclick = stepOut; $('btnReset').onclick = reset;
$('btnPc').onclick = () => fw && reveal(m.cpu.r[15], true);
$('noticeClose').onclick = () => notice();
$('haltFault').onchange = e => { m.haltOnFault = e.target.checked; };
$('code').onscroll = drawCode;
$('code').onclick = e => { if (e.target.classList.contains('bp')) toggleBp(+e.target.dataset.a); };
$('goto').onchange = e => { const a = resolve(e.target.value); if (a === null || !fw || !reveal(a & ~1, true)) notice(`找不到「${e.target.value}」`, true); else notice(); };
$('varFilter').oninput = buildVars;
$('memAddr').onchange = renderMem;
const memMove = d => { const b = memBase(); if (b !== null) { $('memAddr').value = '0x' + hx(b + d); renderMem(); } };
$('memPrev').onclick = () => memMove(-512); $('memNext').onclick = () => memMove(512);
$('memSp').onclick = () => { $('memAddr').value = '0x' + hx(m.cpu.r[13]); renderMem(); };
$('perSel').onchange = renderPer;
addEventListener('resize', drawCode);
addEventListener('keydown', e => {
  const act = { F5: () => running ? pause() : start(), F10: step, F11: e.shiftKey ? stepOut : stepOver }[e.key];
  if (act && !e.ctrlKey && !e.altKey) { e.preventDefault(); act(); }
});
let dragDepth = 0;
addEventListener('dragenter', e => { e.preventDefault(); dragDepth++; $('drop').hidden = false; });
addEventListener('dragleave', () => { if (--dragDepth <= 0) { dragDepth = 0; $('drop').hidden = true; } });
addEventListener('dragover', e => e.preventDefault());
addEventListener('drop', async e => {
  e.preventDefault(); dragDepth = 0; $('drop').hidden = true;
  const it = e.dataTransfer.items[0], f = e.dataTransfer.files[0];
  if (!f) return;
  const h = it.getAsFileSystemHandle ? await it.getAsFileSystemHandle().catch(() => null) : null;
  if (h && h.kind === 'file') loadHandle(h); else loadBuffer(await f.arrayBuffer(), f.name);
});

refresh(true);
$('btnDemo').click();
