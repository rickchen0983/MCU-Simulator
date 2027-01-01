'use strict';
/*
 * STM32F030R8 周邊模型。
 *
 * 每個周邊實作:
 *   read(off, peek)       peek=true 時不得有副作用(供 UI 讀取)
 *   write(off, val, mask) mask 標示實際寫入的位元 (byte/halfword 寫入時不是全 1)
 *   tick(n)               前進 n 個 HCLK 週期
 *   next()                距離下一個「需要 CPU 知道」的事件還有幾個 HCLK 週期
 *   irq()                 目前拉高的 IRQ 線 (bitmask)
 */
class Periph {
  constructor(m, name, regs) { this.m = m; this.name = name; this.regs = regs; this.reset(); }
  reset() { this.v = {}; }
  read(off) { return this.v[off] || 0; }
  write(off, val, mask) { this.v[off] = ((this.read(off, true) & ~mask) | (val & mask)) >>> 0; }
  tick() {}
  next() { return Infinity; }
  irq() { return 0; }
}
const merge = (old, val, mask) => ((old & ~mask) | (val & mask)) >>> 0;

/** 未模擬的周邊:暫存器可讀寫但沒有行為,首次存取會警告 */
class Stub extends Periph {
  read(off, peek) { if (!peek) this.warn(); return super.read(off); }
  write(off, val, mask) { this.warn(); super.write(off, val, mask); }
  warn() { this.m.log('warn', 'stub-' + this.name, `韌體使用了尚未模擬的周邊 ${this.name},暫存器可讀寫但不會有任何動作`); }
}

// ------------------------------------------------------------------ RCC
class Rcc extends Periph {
  reset() {
    this.v = { 0x00: 0x83, 0x14: 0x14, 0x24: 0x0C000000, 0x34: 0x80 };
    this.update();
  }
  setResetFlag(bit) { this.v[0x24] = (this.v[0x24] | (1 << bit)) >>> 0; }
  write(off, val, mask) {
    const v = this.v;
    let n = merge(v[off] || 0, val, mask);
    switch (off) {
      case 0x00: {                                   // CR:震盪器立即就緒
        const sw = ((v[4] || 0) >> 2) & 3;
        if (sw === 0) n |= 1;                        // 正在使用的時脈來源不能關閉
        if (sw === 1) n |= 1 << 16;
        if (sw === 2) n |= 1 << 24;
        n &= ~((1 << 1) | (1 << 17) | (1 << 25));
        if (n & 1) n |= 2;
        if (n & (1 << 16)) n |= 1 << 17;
        if (n & (1 << 24)) n |= 1 << 25;
        break;
      }
      case 0x04:
        if ((v[0] & (1 << 24)) && ((n ^ (v[4] || 0)) & 0x3F0000)) {
          this.m.log('warn', 'pll-cfg', 'PLL 開啟時修改了 PLL 設定,真實硬體會忽略這次修改');
          n = (n & ~0x3F0000) | ((v[4] || 0) & 0x3F0000);
        }
        break;
      case 0x0C: case 0x10: case 0x28: this.v[off] = n >>> 0; this.m.peripheralReset(off, n); return;
      case 0x08: n = 0; break;
      case 0x24: {
        let flags = (v[0x24] & 0xFF000000) >>> 0;
        if (val & mask & (1 << 24)) flags = 0;
        n = (flags | (n & 1) | ((n & 1) << 1)) >>> 0;
        break;
      }
      case 0x34: n = (n & ~2) | ((n & 1) << 1); break;
      case 0x20: n = (n & ~2) | ((n & 1) << 1); break;
    }
    v[off] = n >>> 0;
    if (off === 0 || off === 4 || off === 0x2C || off === 0x30) this.update();
  }
  /** 依暫存器重新計算時脈樹 */
  update() {
    const cr = this.v[0] || 0, HSI = 8e6, HSE = 8e6;
    let cfgr = this.v[4] || 0;
    const ready = [cr & 2, cr & (1 << 17), cr & (1 << 25)];
    const sw = cfgr & 3, sws = (cfgr >> 2) & 3;
    const use = sw < 3 && ready[sw] ? sw : sws;
    this.v[4] = cfgr = ((cfgr & ~0xC) | (use << 2)) >>> 0;
    const mul = Math.min(16, ((cfgr >> 18) & 15) + 2);
    const prediv = ((this.v[0x2C] || 0) & 15) + 1;
    const pll = ((cfgr >> 16) & 1 ? HSE / prediv : HSI / 2) * mul;
    this.sysclk = [HSI, HSE, pll][use];
    this.source = ['HSI', 'HSE', 'PLL'][use];
    const hp = (cfgr >> 4) & 15, pp = (cfgr >> 8) & 7;
    this.ahbDiv = hp < 8 ? 1 : [2, 4, 8, 16, 64, 128, 256, 512][hp - 8];
    this.apbDiv = pp < 4 ? 1 : 2 << (pp - 4);
    this.hclk = this.sysclk / this.ahbDiv;
    this.pclk = this.hclk / this.apbDiv;
    this.timDiv = this.apbDiv <= 2 ? 1 : this.apbDiv / 2;    // 計時器時脈相對 HCLK 的除數
    this.m.onClockChange(this);
  }
  enabled(reg, bit) { return ((this.v[reg] || 0) >>> bit) & 1; }
}

// ------------------------------------------------------------------ FLASH 控制器
class FlashCtl extends Periph {
  reset() { this.v = { 0x00: 0x30, 0x10: 0x80, 0x1C: 0x3FFFFF2, 0x20: 0xFFFFFFFF }; this.key = 0; }
  read(off) { return off === 4 || off === 8 ? 0 : super.read(off); }
  write(off, val, mask) {
    const v = this.v;
    switch (off) {
      case 0x00: v[0] = (val & mask & 0x17) | ((val & 0x10) << 1); this.m.onClockChange(this.m.rcc); break;
      case 0x04:
        if (this.key === 0 && val === 0x45670123) this.key = 1;
        else if (this.key === 1 && val === 0xCDEF89AB) { v[0x10] &= ~0x80; this.key = 0; } else this.key = -1;
        break;
      case 0x0C: v[0x0C] = (v[0x0C] || 0) & ~(val & mask & 0x34); break;
      case 0x10:
        if ((v[0x10] & 0x80) && !(val & 0x80)) break;        // 鎖定中,忽略
        v[0x10] = merge(v[0x10], val, mask) & ~0x40;
        if (val & mask & 0x40) {
          if (v[0x10] & 2) this.m.eraseFlash((v[0x14] || 0) & ~0x3FF, 0x400);
          else if (v[0x10] & 4) this.m.eraseFlash(MAP.FLASH, MAP.FLASH_SIZE);
          v[0x0C] = (v[0x0C] || 0) | 0x20;
        }
        break;
      case 0x14: v[0x14] = val; break;
    }
  }
  irq() {
    const cr = this.v[0x10], sr = this.v[0x0C] || 0;
    return ((cr & 0x1000) && (sr & 0x20)) || ((cr & 0x400) && (sr & 0x14)) ? 1 << 3 : 0;
  }
  get canProgram() { return (this.v[0x10] & 0x81) === 1; }
  programmed(ok) { this.v[0x0C] = (this.v[0x0C] || 0) | (ok ? 0x20 : 0x04); }
}

// ------------------------------------------------------------------ GPIO
class Gpio extends Periph {
  constructor(m, name, regs, index) { super(m, name, regs); this.index = index; }
  reset() {
    const a = this.name === 'GPIOA';
    this.v = { 0x00: a ? 0x28000000 : 0, 0x0C: a ? 0x24000000 : 0 };
    this.ext = this.ext || new Array(16).fill(null);    // 外部驅動:null 浮接, 0, 1
    this.idr = this.idr || 0;
    if (this.index !== undefined) this.recalc();
  }
  mode(p) { return (this.v[0] >>> (p * 2)) & 3; }
  af(p) { return ((this.v[p < 8 ? 0x20 : 0x24] || 0) >>> ((p & 7) * 4)) & 15; }
  /** 腳位的實際電位:0 / 1 / null(浮接或類比) */
  level(p) {
    const mode = this.mode(p), pull = (this.v[0x0C] >>> (p * 2)) & 3;
    const passive = this.ext[p] !== null ? this.ext[p] : pull === 1 ? 1 : pull === 2 ? 0 : null;
    if (mode === 1) {
      const o = ((this.v[0x14] || 0) >>> p) & 1;
      return o && ((this.v[4] || 0) >>> p) & 1 ? passive : o;
    }
    if (mode === 2) { const t = this.m.timerPin(this.index, p); return t ? t.level : passive; }
    return passive;
  }
  recalc() {
    let n = 0;
    for (let p = 0; p < 16; p++) if (this.mode(p) !== 3 && this.level(p) === 1) n |= 1 << p;
    const changed = n ^ this.idr;
    this.idr = n;
    if (changed) this.m.exti.edges(this.index, changed, n);
  }
  setExt(p, val) { this.ext[p] = val; this.recalc(); }
  read(off) {
    if (off === 0x10) return this.idr;
    if (off === 0x18 || off === 0x28) return 0;
    return super.read(off);
  }
  write(off, val, mask) {
    const v = this.v;
    val = (val & mask) >>> 0;
    switch (off) {
      case 0x10: return;
      case 0x14: v[0x14] = merge(v[0x14] || 0, val, mask) & 0xFFFF; break;
      case 0x18: v[0x14] = ((v[0x14] || 0) & ~(val >>> 16)) | (val & 0xFFFF); break;
      case 0x28: v[0x14] = (v[0x14] || 0) & ~val; break;
      default: super.write(off, val, mask);
    }
    this.recalc();
  }
}

// ------------------------------------------------------------------ SYSCFG / EXTI
class Syscfg extends Periph {
  write(off, val, mask) { super.write(off, val, mask); if (off === 0) this.m.setMemMode(this.v[0] & 3); }
  reset() { this.v = {}; this.m.setMemMode(0); }
  port(line) { return ((this.v[8 + (line >> 2) * 4] || 0) >> ((line & 3) * 4)) & 15; }
}
class Exti extends Periph {
  reset() { this.v = { 0: 0x0F940000 }; }
  edges(port, changed, now) {
    for (let p = 0; p < 16; p++) {
      if (!((changed >> p) & 1) || this.m.syscfg.port(p) !== port) continue;
      if (((this.v[(now >> p) & 1 ? 8 : 0xC] || 0) >> p) & 1) this.trigger(1 << p);
    }
  }
  trigger(bits) {
    this.v[0x14] = ((this.v[0x14] || 0) | (bits & (this.v[0] || 0))) >>> 0;
    if (bits & (this.v[4] || 0)) { this.m.cpu.event = 1; this.m.cpu.irqCheck = true; }
  }
  write(off, val, mask) {
    val = (val & mask) >>> 0;
    if (off === 0x14) { this.v[0x14] = ((this.v[0x14] || 0) & ~val) >>> 0; this.v[0x10] = ((this.v[0x10] || 0) & ~val) >>> 0; return; }
    if (off === 0x10) { const rise = val & ~(this.v[0x10] || 0); this.v[0x10] = ((this.v[0x10] || 0) | val) >>> 0; this.trigger(rise); return; }
    super.write(off, val, mask);
  }
  irq() {
    const p = (this.v[0x14] || 0) & (this.v[0] || 0);
    return (p & 3 ? 1 << 5 : 0) | (p & 0xC ? 1 << 6 : 0) | (p & 0xFFF0 ? 1 << 7 : 0);
  }
}

// ------------------------------------------------------------------ 計時器
class Timer extends Periph {
  /** cfg: { ch: 通道數, irqUp, irqCc, moe: 是否有 BDTR, rcr, basic } */
  constructor(m, name, regs, cfg) { super(m, name, regs); this.cfg = cfg; }
  reset() {
    this.v = { 0x2C: 0xFFFF };
    this.cnt = 0; this.pscCnt = 0; this.psc = 0; this.arr = 0xFFFF; this.rep = 0;
    this.ccr = [0, 0, 0, 0]; this.ref = [0, 0, 0, 0]; this.sr = 0; this.frac = 0;
  }
  get cr1() { return this.v[0] || 0; }
  get down() { return (this.cr1 & 0x70) === 0x10; }
  ocMode(c) { return ((this.v[c < 2 ? 0x18 : 0x1C] || 0) >> ((c & 1) * 8 + 4)) & 7; }
  ocPreload(c) { return ((this.v[c < 2 ? 0x18 : 0x1C] || 0) >> ((c & 1) * 8 + 3)) & 1; }
  ccs(c) { return ((this.v[c < 2 ? 0x18 : 0x1C] || 0) >> ((c & 1) * 8)) & 3; }

  read(off) {
    if (off === 0x10) return this.sr;
    if (off === 0x24) return this.cnt;
    if (off === 0x14) return 0;
    return super.read(off);
  }
  write(off, val, mask) {
    const v = this.v;
    switch (off) {
      case 0x10: this.sr &= val | ~mask; return;
      case 0x24: this.cnt = val & 0xFFFF; return;
      case 0x14:
        if (val & 1) {
          this.loadShadow(); this.cnt = this.down ? this.arr : 0; this.pscCnt = 0; this.frac = 0;
          this.rep = this.cfg.rcr ? v[0x30] || 0 : 0;
          if (!(this.cr1 & 4) && !(this.cr1 & 2)) this.sr |= 1;
        }
        for (let c = 0; c < this.cfg.ch; c++) if (val & (2 << c)) this.sr |= 2 << c;
        return;
    }
    super.write(off, val, mask);
    if (off === 0) {
      if ((v[0] & 0x60)) this.m.log('warn', this.name + 'cms', `${this.name} 的中央對齊模式尚未支援,以向上計數模擬`);
    } else if (off === 0x2C) {
      v[0x2C] &= 0xFFFF;
      if (!(this.cr1 & 0x80)) this.arr = v[0x2C];
    } else if (off >= 0x34 && off <= 0x40) {
      const c = (off - 0x34) >> 2;
      if (!this.ocPreload(c)) this.ccr[c] = v[off] & 0xFFFF;
    } else if (off === 0x08 && (v[8] & 7)) {
      this.m.log('warn', this.name + 'smcr', `${this.name} 的從模式 / 編碼器模式尚未支援`);
    } else if (off === 0x18 || off === 0x1C) {
      for (let c = 0; c < this.cfg.ch; c++) {
        if (this.ccs(c)) this.m.log('warn', this.name + 'ic', `${this.name} 的輸入捕捉尚未支援`);
        if (this.ocMode(c) === 4) this.ref[c] = 0;
        if (this.ocMode(c) === 5) this.ref[c] = 1;
      }
    } else if (off === 0x0C && (v[0x0C] & 0x5F00)) {
      this.m.log('warn', 'dma', '韌體啟用了 DMA 請求,但 DMA 尚未模擬');
    }
  }
  loadShadow() {
    this.psc = (this.v[0x28] || 0) & 0xFFFF;
    this.arr = this.v[0x2C] & 0xFFFF;
    for (let c = 0; c < 4; c++) this.ccr[c] = (this.v[0x34 + c * 4] || 0) & 0xFFFF;
  }
  matched(c) {
    this.sr |= 2 << c;
    const mode = this.ocMode(c);
    if (mode === 1) this.ref[c] = 1; else if (mode === 2) this.ref[c] = 0; else if (mode === 3) this.ref[c] ^= 1;
  }
  overflow() {
    this.cnt = this.down ? this.arr : 0;
    if (this.rep > 0) { this.rep--; return; }
    if (this.cr1 & 2) return;                              // UDIS
    this.loadShadow();
    if (this.down) this.cnt = this.arr;
    this.rep = this.cfg.rcr ? this.v[0x30] || 0 : 0;
    this.sr |= 1;
    if (this.cr1 & 8) this.v[0] &= ~1;                     // OPM
  }
  tick(n) {
    if (!(this.cr1 & 1)) return;
    const div = this.m.rcc.timDiv;
    if (div > 1) { const t = this.frac + n; n = Math.floor(t / div); this.frac = t % div; }
    while (n > 0 && (this.cr1 & 1) && this.arr) {
      const down = this.down, per = this.psc + 1;
      const first = Math.max(1, per - this.pscCnt);
      if (n < first) { this.pscCnt += n; return; }
      const avail = 1 + Math.floor((n - first) / per);     // 可前進的計數
      const beyond = !down && this.cnt > this.arr;         // ARR 被改小,需數到 0xFFFF 才回捲
      const toWrap = down ? this.cnt + 1 : beyond ? 0x10000 - this.cnt : this.arr - this.cnt + 1;
      const steps = Math.min(avail, toWrap), old = this.cnt;
      n -= first + (steps - 1) * per;
      this.pscCnt = 0;
      const wrap = steps === toWrap;
      for (let c = 0; c < this.cfg.ch; c++) {
        const q = this.ccr[c];
        if (down ? q < old && q >= old - steps && q >= 0 : q > old && q <= (wrap ? (beyond ? 0xFFFF : this.arr) : old + steps)) this.matched(c);
      }
      if (!wrap) { this.cnt = down ? old - steps : old + steps; continue; }
      if (beyond) this.cnt = 0; else this.overflow();
      for (let c = 0; c < this.cfg.ch; c++) if (this.ccr[c] === this.cnt) this.matched(c);
    }
  }
  next() {
    if (!(this.cr1 & 1) || !this.arr) return Infinity;
    const dier = this.v[0x0C] || 0;
    let best = Infinity;
    const down = this.down;
    const beyond = !down && this.cnt > this.arr;
    const toWrap = down ? this.cnt + 1 : beyond ? 0x10000 - this.cnt : this.arr - this.cnt + 1;
    if ((dier & 1) && !(this.sr & 1)) best = toWrap;
    for (let c = 0; c < this.cfg.ch; c++) {
      if (!(dier & (2 << c)) || (this.sr & (2 << c))) continue;
      const q = this.ccr[c];
      const dist = down ? this.cnt - q : q - this.cnt;
      best = Math.min(best, dist > 0 ? dist : toWrap);
    }
    if (best === Infinity) return best;
    const per = this.psc + 1;
    return Math.max(1, (Math.max(1, per - this.pscCnt) + (best - 1) * per) * this.m.rcc.timDiv - this.frac);
  }
  irq() {
    const f = this.sr & (this.v[0x0C] || 0);
    return (f & 1 ? 1 << this.cfg.irqUp : 0) | (f & 0x1E ? 1 << this.cfg.irqCc : 0);
  }
  /** 通道輸出狀態 { level, duty, freq };未啟用輸出時回傳 null */
  output(c) {
    if (!(((this.v[0x20] || 0) >> (c * 4)) & 1)) return null;
    if (this.cfg.moe && !((this.v[0x44] || 0) & 0x8000)) return null;
    const mode = this.ocMode(c), per = this.arr + 1, q = this.ccr[c];
    let level = this.ref[c], duty = level;
    if (mode === 6 || mode === 7) {
      level = this.cnt < q ? 1 : 0;
      duty = Math.min(1, q / per);
      if (mode === 7) { level ^= 1; duty = 1 - duty; }
    }
    if (((this.v[0x20] || 0) >> (c * 4 + 1)) & 1) { level ^= 1; duty = 1 - duty; }
    return { level, duty, freq: this.m.rcc.hclk / this.m.rcc.timDiv / (this.psc + 1) / per, pwm: mode >= 6, running: !!(this.cr1 & 1), timer: this.name, ch: c + 1 };
  }
}

// ------------------------------------------------------------------ USART
class Usart extends Periph {
  constructor(m, name, regs, cfg) { super(m, name, regs); this.cfg = cfg; }
  reset() {
    this.v = {};
    this.isr = 0xC0; this.tdr = 0; this.rdr = 0;
    this.shift = null; this.txLeft = 0; this.rxLeft = 0; this.rxCur = null; this.idleLeft = 0;
    this.rxq = this.rxq || [];
  }
  get cr1() { return this.v[0] || 0; }
  get clock() {
    const r = this.m.rcc;
    if (this.cfg.sw) { const s = (r.v[0x30] || 0) & 3; if (s === 1) return r.sysclk; if (s === 3) return 8e6; }
    return r.pclk;
  }
  get baud() {
    const brr = this.v[0x0C] || 0;
    if (!brr) return 0;
    return this.cr1 & 0x8000 ? 2 * this.clock / ((brr & 0xFFF0) | ((brr & 7) << 1)) : this.clock / brr;
  }
  frame() {
    const stop = [1, 0.5, 2, 1.5][((this.v[4] || 0) >> 12) & 3];
    return Math.max(1, Math.round((1 + (this.cr1 & 0x1000 ? 9 : 8) + stop) * this.m.rcc.hclk / this.baud));
  }
  dataMask() { return (this.cr1 & 0x400) && !(this.cr1 & 0x1000) ? 0x7F : 0xFF; }
  read(off, peek) {
    switch (off) {
      case 0x1C: {
        const en = this.cr1 & 1;
        return this.isr | (this.rxCur !== null ? 1 << 16 : 0) | (en && this.cr1 & 8 ? 1 << 21 : 0) | (en && this.cr1 & 4 ? 1 << 22 : 0);
      }
      case 0x20: return 0;
      case 0x24: if (!peek) this.isr &= ~0x20; return this.rdr;
      case 0x28: return this.tdr;
      default: return super.read(off);
    }
  }
  write(off, val, mask) {
    switch (off) {
      case 0x1C: case 0x24: return;
      case 0x20: this.isr &= ~(val & 0x5F); return;
      case 0x18: if (val & 8) this.isr &= ~0x20; if (val & 16) this.isr |= 0x80; return;
      case 0x28:
        if ((this.cr1 & 9) !== 9) { this.m.log('warn', this.name + 'dis', `${this.name} 尚未啟用傳送 (UE/TE) 就寫入 TDR,資料遺失`); return; }
        if (!(this.isr & 0x80)) this.m.log('warn', this.name + 'ovw', `${this.name} 在 TXE=0 時寫入 TDR,前一個位元組被覆蓋`);
        this.tdr = val & 0x1FF;
        this.isr &= ~0xC0;
        if (this.shift === null) this.startTx();
        return;
      case 0x08: if (val & 0xC0) this.m.log('warn', 'dma', '韌體啟用了 DMA 請求,但 DMA 尚未模擬'); break;
    }
    super.write(off, val, mask);
    if (off === 0 && !(this.cr1 & 1)) { this.isr = 0xC0; this.shift = null; this.rxCur = null; this.idleLeft = 0; }
  }
  startTx() {
    if (!this.baud) { this.m.log('warn', this.name + 'brr', `${this.name} 的 BRR 為 0,無法傳送`); return; }
    this.shift = this.tdr; this.isr |= 0x80; this.txLeft = this.frame();
  }
  /** 外部 (終端機) 送入一個位元組 */
  receive(byte) { this.rxq.push(byte & 0xFF); }
  get rxOn() { return (this.cr1 & 5) === 5 && this.baud > 0; }
  tick(n) {
    let t = n;
    while (this.shift !== null && t >= this.txLeft) {
      t -= this.txLeft;
      this.m.onUartTx(this, this.shift & this.dataMask());
      this.shift = null;
      if (!(this.isr & 0x80)) this.startTx(); else this.isr |= 0x40;
    }
    if (this.shift !== null) this.txLeft -= t;

    t = n;
    if (!this.rxOn) return;
    while (t > 0) {
      if (this.rxCur === null) {
        if (!this.rxq.length) break;
        this.rxCur = this.rxq.shift(); this.rxLeft = this.frame(); this.idleLeft = 0;
      }
      if (t < this.rxLeft) { this.rxLeft -= t; return; }
      t -= this.rxLeft;
      if (this.isr & 0x20) {
        this.isr |= 8;
        this.m.log('warn', this.name + 'ore', `${this.name} 接收溢位 (ORE):韌體來不及讀取 RDR,資料遺失`);
      } else if (this.m.uartRouted(this, 'rx')) { this.rdr = this.rxCur & this.dataMask(); this.isr |= 0x20; }
      else this.m.log('warn', this.name + 'rxpin', `${this.name} 收到資料,但沒有腳位設為該 USART 的 RX 複用功能`);
      this.rxCur = null;
      if (!this.rxq.length) this.idleLeft = this.frame();
    }
    if (this.idleLeft > 0) { this.idleLeft -= t; if (this.idleLeft <= 0) { this.idleLeft = 0; this.isr |= 0x10; } }
  }
  next() {
    let d = this.shift !== null ? this.txLeft : Infinity;
    if (this.rxOn) {
      if (this.rxCur !== null) d = Math.min(d, this.rxLeft);
      else if (this.rxq.length) d = 1;
      else if (this.idleLeft > 0) d = Math.min(d, this.idleLeft);
    }
    return d;
  }
  irq() {
    const c = this.cr1, s = this.isr;
    return (s & c & 0xD0) || ((c & 0x20) && (s & 0x28)) || ((this.v[8] & 1) && (s & 0xE)) ? 1 << this.cfg.irq : 0;
  }
}

// ------------------------------------------------------------------ ADC
class Adc extends Periph {
  reset() { this.v = { 0x10: 0x8000, 0x20: 0xFFF0FFF & 0xFFF }; this.isr = 0; this.dr = 0; this.left = 0; this.seq = null; this.cal = 0; }
  read(off, peek) {
    if (off === 0) return this.isr;
    if (off === 0x40) { if (!peek) { this.isr &= ~4; if (this.waiting) { this.waiting = false; this.advance(); } } return this.dr; }
    return super.read(off);
  }
  /** 一個 ADC 時脈等於幾個 HCLK */
  clk() {
    const mode = (this.v[0x10] || 0) >>> 30, r = this.m.rcc;
    return mode === 1 ? 2 * r.apbDiv : mode === 2 ? 4 * r.apbDiv : r.hclk / 14e6;
  }
  write(off, val, mask) {
    val = (val & mask) >>> 0;
    if (off === 0) { this.isr &= ~val; return; }
    if (off !== 8) { super.write(off, val, mask); return; }
    let cr = this.v[8] || 0;
    if ((val & 0x80000000) && !(cr & 1)) { cr = (cr | 0x80000000) >>> 0; this.cal = Math.ceil(83 * this.clk()); }
    if ((val & 1) && !(cr & 0x80000000)) { cr |= 1; this.isr |= 1; }
    if ((val & 16) && (cr & 4)) { cr &= ~4; this.seq = null; this.waiting = false; }
    if ((val & 2) && (cr & 1) && !(cr & 4)) cr &= ~1;
    this.v[8] = cr >>> 0;
    if ((val & 4) && (cr & 1) && !(cr & 4)) {
      if ((this.v[0x0C] || 0) & 0xC00) { this.m.log('warn', 'adc-ext', 'ADC 的硬體觸發尚未支援'); return; }
      if (!this.v[0x28]) { this.m.log('warn', 'adc-ch', 'ADC 啟動轉換時沒有選擇任何通道 (CHSELR=0)'); return; }
      this.v[8] |= 4;
      this.begin();
    } else if ((val & 4) && !(cr & 1)) this.m.log('warn', 'adc-en', 'ADC 尚未啟用 (ADEN=0) 就啟動轉換');
  }
  begin() {
    this.seq = [];
    for (let i = 0; i < 18; i++) if (((this.v[0x28] || 0) >> i) & 1) this.seq.push(i);
    if ((this.v[0x0C] || 0) & 4) this.seq.reverse();
    this.arm();
  }
  arm() {
    const smp = [1.5, 7.5, 13.5, 28.5, 41.5, 55.5, 71.5, 239.5][(this.v[0x14] || 0) & 7];
    this.left = Math.max(1, Math.round((smp + [12.5, 11.5, 9.5, 7.5][((this.v[0x0C] || 0) >> 3) & 3]) * this.clk()));
  }
  advance() {
    if (!this.seq) return;
    if (this.seq.length) { this.arm(); return; }
    this.isr |= 8;
    if ((this.v[0x0C] || 0) & 0x2000) this.begin(); else { this.seq = null; this.v[8] &= ~4; }
  }
  tick(n) {
    if (this.cal > 0) { this.cal -= n; if (this.cal <= 0) { this.cal = 0; this.v[8] = (this.v[8] & 0x7FFFFFFF) >>> 0; } }
    while (this.seq && !this.waiting && n >= this.left) {
      n -= this.left;
      const cfg = this.v[0x0C] || 0, ch = this.seq.shift();
      if (ch < 16) this.checkPin(ch);
      let val = this.m.analog(ch);
      const res = (cfg >> 3) & 3;
      val >>= res * 2;
      if (cfg & 0x20) val = res === 3 ? val << 2 : val << (4 + res * 2);
      if (this.isr & 4) { this.isr |= 16; if (cfg & 0x1000) this.dr = val; } else this.dr = val;
      this.isr |= 6;
      if ((cfg & 0x4000) && this.seq.length + (cfg & 0x2000) > 0) { this.waiting = true; return; }
      this.advance();
    }
    if (this.seq && !this.waiting) this.left -= n;
  }
  checkPin(ch) {
    const [port, pin] = ch < 8 ? [0, ch] : ch < 10 ? [1, ch - 8] : [2, ch - 10];
    if (this.m.gpio[port].mode(pin) !== 3) this.m.log('warn', 'adc-pin' + ch, `ADC 轉換通道 ${ch},但 P${'ABC'[port]}${pin} 未設為類比模式`);
  }
  next() { return Math.max(1, Math.min(this.cal || Infinity, this.seq && !this.waiting ? this.left : Infinity)); }
  irq() { return this.isr & (this.v[4] || 0) & 0x9F ? 1 << 12 : 0; }
}

// ------------------------------------------------------------------ IWDG
class Iwdg extends Periph {
  reset() { this.v = { 8: 0xFFF, 0x10: 0xFFF }; this.on = false; this.unlocked = false; this.left = 0; }
  read(off) { return off === 0 ? 0 : super.read(off); }
  reload() { this.left = ((this.v[8] & 0xFFF) + 1) * (4 << Math.min(6, this.v[4] || 0)) * this.m.rcc.hclk / 40000; }
  write(off, val, mask) {
    if (off === 0) {
      const k = val & 0xFFFF;
      this.unlocked = k === 0x5555;
      if (k === 0xCCCC && !this.on) { this.on = true; this.reload(); }
      if (k === 0xAAAA) this.reload();
    } else if (off !== 0xC && this.unlocked) super.write(off, val, mask);
  }
  tick(n) { if (this.on) { this.left -= n; if (this.left <= 0) this.m.requestReset('IWDG', 29, '獨立看門狗逾時'); } }
  next() { return this.on ? Math.max(1, Math.ceil(this.left)) : Infinity; }
}

// ------------------------------------------------------------------ CRC
class Crc extends Periph {
  reset() { this.v = { 0x10: 0xFFFFFFFF }; this.crc = 0xFFFFFFFF; }
  read(off) { return off === 0 ? this.crc : super.read(off); }
  write(off, val, mask) {
    if (off === 0) {
      const bytes = mask === 0xFFFFFFFF ? 4 : mask === 0xFFFF ? 2 : 1;
      let c = this.crc;
      if (this.v[8] & 0xE0) this.m.log('warn', 'crc-rev', 'CRC 的位元反轉功能尚未支援');
      for (let i = bytes * 8 - 1; i >= 0; i--) {
        const top = (c >>> 31) ^ ((val >>> i) & 1);
        c = (c << 1) >>> 0;
        if (top) c = (c ^ 0x04C11DB7) >>> 0;
      }
      this.crc = c;
      return;
    }
    super.write(off, val, mask);
    if (off === 8 && (val & 1)) { this.crc = this.v[0x10] >>> 0; this.v[8] &= ~1; }
  }
}

class Dbgmcu extends Periph { read(off) { return off === 0 ? 0x10006440 : super.read(off); } }

// ------------------------------------------------------------------ Cortex-M 系統周邊:SysTick / NVIC / SCB (0xE000E000)
class Ppb extends Periph {
  reset() { this.ctrl = 0; this.load = 0; this.val = 0; this.flag = 0; this.frac = 0; this.v = {}; }
  tick(n) {
    if (!(this.ctrl & 1)) return;
    if (!(this.ctrl & 4)) { const t = this.frac + n; n = t >> 3; this.frac = t & 7; }
    if (!this.load && !this.val) return;
    while (n > 0) {
      const d = this.val || this.load + 1;
      if (n < d) { this.val = d - n; return; }
      n -= d;
      this.val = 0;
      this.flag = 1;
      if (this.ctrl & 2) this.m.cpu.setPending(EXC.SYSTICK);
      if (!this.load) return;
      if (n > this.load + 1) n %= this.load + 1;
    }
  }
  next() {
    if ((this.ctrl & 3) !== 3 || (!this.load && !this.val)) return Infinity;
    const d = this.val || this.load + 1;
    return this.ctrl & 4 ? d : Math.max(1, d * 8 - this.frac);
  }
  bits(arr) { let w = 0; for (let i = 0; i < 32; i++) if (arr[16 + i]) w |= 1 << i; return w >>> 0; }
  read(off, peek) {
    const c = this.m.cpu;
    if (off >= 0x400 && off < 0x420) {
      let w = 0;
      for (let i = 0; i < 4; i++) w |= c.prio[16 + off - 0x400 + i] << (i * 8);
      return w >>> 0;
    }
    switch (off) {
      case 0x010: { const v = this.ctrl | (this.flag << 16); if (!peek) this.flag = 0; return v; }
      case 0x014: return this.load;
      case 0x018: return this.val;
      case 0x01C: return 0x40001770;
      case 0x100: case 0x180: return this.bits(c.enable);
      case 0x200: case 0x280: return this.bits(c.pend);
      case 0xD00: return 0x410CC200;
      case 0xD04: {
        let any = 0;
        for (let i = 16; i < NUM_EXC; i++) any |= c.pend[i];
        let vp = 0, bp = 999;
        for (let i = 2; i < NUM_EXC; i++) if (c.pend[i] && c.enable[i] && c.prio[i] < bp) { vp = i; bp = c.prio[i]; }
        return ((c.pend[2] << 31) | (c.pend[14] << 28) | (c.pend[15] << 26) | (any << 22) | (vp << 12) | c.ipsr) >>> 0;
      }
      case 0xD0C: return 0xFA050000;
      case 0xD10: return c.scr;
      case 0xD14: return 0x208;
      case 0xD1C: return (c.prio[11] << 24) >>> 0;
      case 0xD20: return ((c.prio[14] << 16) | (c.prio[15] << 24)) >>> 0;
      default: return 0;
    }
  }
  write(off, val, mask) {
    const c = this.m.cpu;
    val = (val & mask) >>> 0;
    if (off >= 0x400 && off < 0x420) {
      for (let i = 0; i < 4; i++) if ((mask >>> (i * 8)) & 0xFF) c.prio[16 + off - 0x400 + i] = (val >>> (i * 8)) & 0xC0;
      c.irqCheck = true;
      return;
    }
    const each = f => { for (let i = 0; i < 32; i++) if ((val >>> i) & 1) f(16 + i); };
    switch (off) {
      case 0x010: this.ctrl = val & 7; break;
      case 0x014: this.load = val & 0xFFFFFF; break;
      case 0x018: this.val = 0; this.flag = 0; break;
      case 0x100: each(i => { c.enable[i] = 1; }); break;
      case 0x180: each(i => { c.enable[i] = 0; }); break;
      case 0x200: each(i => c.setPending(i)); break;
      case 0x280: each(i => c.clearPending(i)); break;
      case 0xD04:
        if (val & 0x80000000) c.setPending(EXC.NMI);
        if (val & (1 << 28)) c.setPending(EXC.PENDSV);
        if (val & (1 << 27)) c.clearPending(EXC.PENDSV);
        if (val & (1 << 26)) c.setPending(EXC.SYSTICK);
        if (val & (1 << 25)) c.clearPending(EXC.SYSTICK);
        break;
      case 0xD0C: if ((val >>> 16) === 0x05FA && (val & 4)) this.m.requestReset('SYSRESETREQ', 28, '韌體呼叫 NVIC_SystemReset'); break;
      case 0xD10: c.scr = val & 0x16; if (val & 4) this.m.log('warn', 'deep', 'SLEEPDEEP (Stop/Standby) 以一般 Sleep 模擬,時脈不會停止'); break;
      case 0xD1C: if (mask >>> 24) c.prio[11] = (val >>> 24) & 0xC0; break;
      case 0xD20:
        if ((mask >>> 16) & 0xFF) c.prio[14] = (val >>> 16) & 0xC0;
        if (mask >>> 24) c.prio[15] = (val >>> 24) & 0xC0;
        break;
    }
    c.irqCheck = true;
  }
}
