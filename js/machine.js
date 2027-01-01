'use strict';
/*
 * STM32F030R8 整機:記憶體、匯流排、周邊排程、除錯功能。不依賴 DOM。
 *
 * 時間模型:CPU 每執行一道指令就累積週期 (accum);直到「下一個周邊事件」(deadline)
 * 或韌體存取周邊時,才一次把周邊推進到目前時間。結果與逐週期推進相同,但快得多。
 */
const MAP = { FLASH: 0x08000000, FLASH_SIZE: 64 * 1024, SRAM: 0x20000000, SRAM_SIZE: 8 * 1024, SYS: 0x1FFFEC00, SYS_SIZE: 0x1400 };

const R_TIM = { CR1: 0, CR2: 4, SMCR: 8, DIER: 0xC, SR: 0x10, EGR: 0x14, CCMR1: 0x18, CCMR2: 0x1C, CCER: 0x20, CNT: 0x24, PSC: 0x28, ARR: 0x2C, RCR: 0x30, CCR1: 0x34, CCR2: 0x38, CCR3: 0x3C, CCR4: 0x40, BDTR: 0x44 };
const pick = (o, ks) => Object.fromEntries(ks.split(' ').map(k => [k, o[k]]));
const REGS = {
  RCC: { CR: 0, CFGR: 4, CIR: 8, APB2RSTR: 0xC, APB1RSTR: 0x10, AHBENR: 0x14, APB2ENR: 0x18, APB1ENR: 0x1C, BDCR: 0x20, CSR: 0x24, AHBRSTR: 0x28, CFGR2: 0x2C, CFGR3: 0x30, CR2: 0x34 },
  GPIO: { MODER: 0, OTYPER: 4, OSPEEDR: 8, PUPDR: 0xC, IDR: 0x10, ODR: 0x14, LCKR: 0x1C, AFRL: 0x20, AFRH: 0x24 },
  USART: { CR1: 0, CR2: 4, CR3: 8, BRR: 0xC, RTOR: 0x14, ISR: 0x1C, RDR: 0x24, TDR: 0x28 },
  TIM1: R_TIM,
  TIM3: pick(R_TIM, 'CR1 CR2 SMCR DIER SR CCMR1 CCMR2 CCER CNT PSC ARR CCR1 CCR2 CCR3 CCR4'),
  TIM6: pick(R_TIM, 'CR1 CR2 DIER SR CNT PSC ARR'),
  TIM14: pick(R_TIM, 'CR1 DIER SR CCMR1 CCER CNT PSC ARR CCR1'),
  TIM15: pick(R_TIM, 'CR1 CR2 SMCR DIER SR CCMR1 CCER CNT PSC ARR RCR CCR1 CCR2 BDTR'),
  TIM16: pick(R_TIM, 'CR1 CR2 DIER SR CCMR1 CCER CNT PSC ARR RCR CCR1 BDTR'),
  SYSCFG: { CFGR1: 0, EXTICR1: 8, EXTICR2: 0xC, EXTICR3: 0x10, EXTICR4: 0x14, CFGR2: 0x18 },
  EXTI: { IMR: 0, EMR: 4, RTSR: 8, FTSR: 0xC, SWIER: 0x10, PR: 0x14 },
  ADC: { ISR: 0, IER: 4, CR: 8, CFGR1: 0xC, CFGR2: 0x10, SMPR: 0x14, TR: 0x20, CHSELR: 0x28, DR: 0x40, CCR: 0x308 },
  FLASH: { ACR: 0, SR: 0xC, CR: 0x10, AR: 0x14, OBR: 0x1C, WRPR: 0x20 },
  IWDG: { PR: 4, RLR: 8, SR: 0xC, WINR: 0x10 },
  CRC: { DR: 0, IDR: 4, CR: 8, INIT: 0x10 },
  PWR: { CR: 0, CSR: 4 },
  DBGMCU: { IDCODE: 0, CR: 4, APB1_FZ: 8, APB2_FZ: 0xC },
  PPB: { SYST_CSR: 0x10, SYST_RVR: 0x14, SYST_CVR: 0x18, NVIC_ISER: 0x100, NVIC_ISPR: 0x200, NVIC_IPR0: 0x400, NVIC_IPR1: 0x404, NVIC_IPR2: 0x408, NVIC_IPR3: 0x40C, NVIC_IPR4: 0x410, NVIC_IPR5: 0x414, NVIC_IPR6: 0x418, NVIC_IPR7: 0x41C, CPUID: 0xD00, ICSR: 0xD04, AIRCR: 0xD0C, SCR: 0xD10, CCR: 0xD14, SHPR2: 0xD1C, SHPR3: 0xD20 },
};

const EXC_NAME = {
  2: 'NMI', 3: 'HardFault', 11: 'SVCall', 14: 'PendSV', 15: 'SysTick', 16: 'WWDG', 18: 'RTC', 19: 'FLASH', 20: 'RCC', 21: 'EXTI0_1', 22: 'EXTI2_3', 23: 'EXTI4_15',
  25: 'DMA1_CH1', 26: 'DMA1_CH2_3', 27: 'DMA1_CH4_5', 28: 'ADC1', 29: 'TIM1_BRK_UP_TRG_COM', 30: 'TIM1_CC', 32: 'TIM3', 33: 'TIM6', 35: 'TIM14', 36: 'TIM15',
  37: 'TIM16', 38: 'TIM17', 39: 'I2C1', 40: 'I2C2', 41: 'SPI1', 42: 'SPI2', 43: 'USART1', 44: 'USART2',
};
const excName = n => EXC_NAME[n] || `IRQ${n - 16}`;

// 計時器輸出腳位:[port, pin, AF, timer, channel(0 起算)]
const TIM_PINS = [
  [0, 6, 1, 'TIM3', 0], [1, 4, 1, 'TIM3', 0], [2, 6, 0, 'TIM3', 0], [0, 7, 1, 'TIM3', 1], [1, 5, 1, 'TIM3', 1], [2, 7, 0, 'TIM3', 1],
  [1, 0, 1, 'TIM3', 2], [2, 8, 0, 'TIM3', 2], [1, 1, 1, 'TIM3', 3], [2, 9, 0, 'TIM3', 3],
  [0, 4, 4, 'TIM14', 0], [0, 7, 4, 'TIM14', 0], [1, 1, 0, 'TIM14', 0],
  [0, 8, 2, 'TIM1', 0], [0, 9, 2, 'TIM1', 1], [0, 10, 2, 'TIM1', 2], [0, 11, 2, 'TIM1', 3],
  [0, 2, 0, 'TIM15', 0], [0, 3, 0, 'TIM15', 1], [1, 14, 1, 'TIM15', 0], [1, 15, 1, 'TIM15', 1],
  [0, 6, 5, 'TIM16', 0], [1, 8, 2, 'TIM16', 0], [0, 7, 5, 'TIM17', 0], [1, 9, 2, 'TIM17', 0],
];
const UART_PINS = {
  USART1: { tx: [[0, 9, 1], [1, 6, 0]], rx: [[0, 10, 1], [1, 7, 0]] },
  USART2: { tx: [[0, 2, 1], [0, 14, 1]], rx: [[0, 3, 1], [0, 15, 1]] },
};

class Machine {
  constructor() {
    this.hooks = { log() {}, uart() {}, semihost() {}, reset() {} };
    const mem = n => { const b = new ArrayBuffer(n); return { 1: new Uint8Array(b), 2: new Uint16Array(b), 4: new Uint32Array(b), size: n }; };
    this.flash = mem(MAP.FLASH_SIZE); this.flash[1].fill(0xFF);
    this.sram = mem(MAP.SRAM_SIZE);
    this.sys = mem(MAP.SYS_SIZE); this.sys[1].fill(0xFF);
    const sys16 = (a, v) => { this.sys[2][(a - MAP.SYS) >> 1] = v; };
    sys16(0x1FFFF7BA, 1526);                    // VREFINT_CAL (3.3V, 約 1.23V)
    sys16(0x1FFFF7B8, 1775);                    // TS_CAL1
    sys16(0x1FFFF7CC, 64);                      // Flash 容量 (KB)
    sys16(0x1FFFF800, 0x55AA);                  // 選項位元組:RDP 未保護
    this.low = this.flash;
    this.logs = new Map();
    this.breakpoints = new Set();
    this.watchpoints = [];                      // { addr, size, r, w }
    this.adcIn = new Array(16).fill(0);
    this.cycles = 0; this.accum = 0; this.deadline = Infinity; this.time = 0;
    this.irqLevel = 0;
    this.stopReason = null;
    this.haltOnFault = true;
    this.cpu = new CortexM0(this);

    this.list = [];
    this.pages = new Map();                     // 位址 >> 10 → 周邊
    // gate: [RCC 致能暫存器, 位元, RCC 重置暫存器]
    const add = (p, base, gate) => { p.base = base; p.gate = gate; this.list.push(p); this.pages.set(base >>> 10, p); return p; };
    const AHB = b => [0x14, b, 0x28], APB2 = b => [0x18, b, 0x0C], APB1 = b => [0x1C, b, 0x10];
    this.rcc = add(new Rcc(this, 'RCC', REGS.RCC), 0x40021000);
    this.syscfg = add(new Syscfg(this, 'SYSCFG', REGS.SYSCFG), 0x40010000, APB2(0));
    this.exti = add(new Exti(this, 'EXTI', REGS.EXTI), 0x40010400);
    this.gpio = [];
    [['A', 17, 0], ['B', 18, 1], ['C', 19, 2], ['D', 20, 3], ['F', 22, 5]].forEach(([n, bit, i]) => {
      this.gpio[i] = add(new Gpio(this, 'GPIO' + n, REGS.GPIO, i), 0x48000000 + i * 0x400, AHB(bit));
    });
    this.usart1 = add(new Usart(this, 'USART1', REGS.USART, { irq: 27, sw: true }), 0x40013800, APB2(14));
    this.usart2 = add(new Usart(this, 'USART2', REGS.USART, { irq: 28 }), 0x40004400, APB1(17));
    this.tim = {};
    const tim = (n, regs, base, gate, cfg) => { this.tim[n] = add(new Timer(this, n, REGS[regs], cfg), base, gate); };
    tim('TIM1', 'TIM1', 0x40012C00, APB2(11), { ch: 4, irqUp: 13, irqCc: 14, moe: true, rcr: true });
    tim('TIM3', 'TIM3', 0x40000400, APB1(1), { ch: 4, irqUp: 16, irqCc: 16 });
    tim('TIM6', 'TIM6', 0x40001000, APB1(4), { ch: 0, irqUp: 17, irqCc: 17 });
    tim('TIM14', 'TIM14', 0x40002000, APB1(8), { ch: 1, irqUp: 19, irqCc: 19 });
    tim('TIM15', 'TIM15', 0x40014000, APB2(16), { ch: 2, irqUp: 20, irqCc: 20, moe: true, rcr: true });
    tim('TIM16', 'TIM16', 0x40014400, APB2(17), { ch: 1, irqUp: 21, irqCc: 21, moe: true, rcr: true });
    tim('TIM17', 'TIM16', 0x40014800, APB2(18), { ch: 1, irqUp: 22, irqCc: 22, moe: true, rcr: true });
    this.adc = add(new Adc(this, 'ADC', REGS.ADC), 0x40012400, APB2(9));
    this.flashCtl = add(new FlashCtl(this, 'FLASH', REGS.FLASH), 0x40022000);
    this.iwdg = add(new Iwdg(this, 'IWDG', REGS.IWDG), 0x40003000);
    add(new Crc(this, 'CRC', REGS.CRC), 0x40023000, AHB(6));
    add(new Periph(this, 'PWR', REGS.PWR), 0x40007000, APB1(28));
    add(new Dbgmcu(this, 'DBGMCU', REGS.DBGMCU), 0x40015800);
    for (const [n, base, gate] of [['DMA1', 0x40020000, AHB(0)], ['SPI1', 0x40013000, APB2(12)], ['SPI2', 0x40003800, APB1(14)], ['I2C1', 0x40005400, APB1(21)],
      ['I2C2', 0x40005800, APB1(22)], ['RTC', 0x40002800], ['WWDG', 0x40002C00, APB1(11)]]) add(new Stub(this, n, null), base, gate);
    this.ppb = add(new Ppb(this, 'PPB', REGS.PPB), 0xE000E000);
    this.timed = [this.ppb, this.usart1, this.usart2, ...Object.values(this.tim), this.adc, this.iwdg];
    this.irqSources = [this.exti, this.flashCtl, this.usart1, this.usart2, ...Object.values(this.tim), this.adc];
    this.ready = true;

    this.gpio[2].ext[13] = 1;                   // Nucleo 板:PC13 按鍵有外部上拉
    this.reset();
  }

  // ---- 重置與載入 ----
  reset(cause) {
    this.cycles = 0; this.time = 0;
    this.warmReset();
    this.logs.clear();
  }
  /** 系統重置:保留 SRAM、時間與重置旗標 */
  warmReset(flagBit) {
    const csr = flagBit ? this.rcc.v[0x24] & 0xFF000000 : 0;
    this.accum = 0;
    for (const p of this.list) p.reset();
    if (flagBit) { this.rcc.v[0x24] = (csr | (1 << 26)) >>> 0; this.rcc.setResetFlag(flagBit); }
    this.irqLevel = 0;
    this.resetReq = null;
    this.stopReason = null;
    this.cpu.reset();
    this.reschedule();
  }
  requestReset(kind, bit, why) { if (!this.resetReq) this.resetReq = { kind, bit, why }; }
  load(segments) {
    for (const s of segments) {
      let a = s.addr;
      if (a < MAP.FLASH_SIZE) a += MAP.FLASH;
      const end = a + s.data.length;
      const inFlash = a >= MAP.FLASH && end <= MAP.FLASH + MAP.FLASH_SIZE;
      const inSram = a >= MAP.SRAM && end <= MAP.SRAM + MAP.SRAM_SIZE;
      if (!inFlash && !inSram) {
        throw new Error(`區段 0x${hex8(s.addr)}(${s.data.length} bytes)超出 STM32F030R8 的記憶體範圍 (Flash 64K / SRAM 8K),請確認韌體的目標晶片`);
      }
    }
    this.flash[1].fill(0xFF);
    this.sram[1].fill(0);
    for (const s of segments) {
      const a = s.addr < MAP.FLASH_SIZE ? s.addr + MAP.FLASH : s.addr;
      if (a >= MAP.SRAM) this.sram[1].set(s.data, a - MAP.SRAM);
      else this.flash[1].set(s.data, a - MAP.FLASH);
    }
    this.reset();
  }
  eraseFlash(addr, len) {
    const o = addr - MAP.FLASH;
    if (o < 0 || o + len > MAP.FLASH_SIZE) return;
    this.flash[1].fill(0xFF, o, o + len);
    this.codeChanged = true;
  }
  setMemMode(mode) { this.low = mode === 3 ? this.sram : mode === 1 ? this.sys : this.flash; }

  log(level, key, msg) {
    const e = this.logs.get(key);
    if (e) { e.count++; return; }
    const entry = { level, msg, count: 1, time: this.time, pc: this.cpu ? this.cpu.r[15] : 0 };
    this.logs.set(key, entry);
    this.hooks.log(entry);
  }
  stop(kind, text) { if (!this.stopReason) this.stopReason = { kind, text }; }

  // ---- 匯流排 ----
  /** 取得一般記憶體區域;非記憶體回傳 null */
  region(addr) {
    if (addr >= MAP.FLASH && addr < MAP.FLASH + MAP.FLASH_SIZE) { this.off = addr - MAP.FLASH; return this.flash; }
    if (addr >= MAP.SRAM && addr < MAP.SRAM + MAP.SRAM_SIZE) { this.off = addr - MAP.SRAM; return this.sram; }
    if (addr < this.low.size) { this.off = addr; return this.low; }
    if (addr >= MAP.SYS && addr < MAP.SYS + MAP.SYS_SIZE) { this.off = addr - MAP.SYS; return this.sys; }
    return null;
  }
  fetch(pc) {
    const m = this.region(pc);
    if (!m) throw new Fault(`從無效位址 0x${hex8(pc)} 取指令`, pc);
    return m[2][this.off >> 1];
  }
  read(addr, size) {
    if (addr & (size - 1)) throw new Fault(`未對齊的 ${size * 8} 位元讀取 0x${hex8(addr)}`, addr);
    if (this.watchpoints.length) this.checkWatch(addr, size, false);
    const m = this.region(addr);
    if (m) return m[size][this.off >> (size >> 1)];
    const p = this.findPeriph(addr, false);
    if (!p) return 0;
    this.sync();
    const sh = (addr & 3) * 8, w = p.read(addr - p.base & ~3) >>> 0;
    this.afterAccess();
    return size === 4 ? w : size === 2 ? (w >>> sh) & 0xFFFF : (w >>> sh) & 0xFF;
  }
  write(addr, size, val) {
    if (addr & (size - 1)) throw new Fault(`未對齊的 ${size * 8} 位元寫入 0x${hex8(addr)}`, addr);
    if (this.watchpoints.length) this.checkWatch(addr, size, true, val);
    const m = this.region(addr);
    if (m === this.sram) { m[size][this.off >> (size >> 1)] = val; return; }
    if (m === this.flash) { this.programFlash(addr, size, val); return; }
    if (m) throw new Fault(`寫入唯讀的系統記憶體 0x${hex8(addr)}`, addr);
    const p = this.findPeriph(addr, true);
    if (!p) return;
    this.sync();
    const sh = (addr & 3) * 8;
    const mask = size === 4 ? 0xFFFFFFFF : ((size === 2 ? 0xFFFF : 0xFF) << sh) >>> 0;
    p.write(addr - p.base & ~3, (val << sh) >>> 0, mask);
    this.afterAccess();
  }
  programFlash(addr, size, val) {
    const i = this.off >> 1;
    if (!this.flashCtl.canProgram) throw new Fault(`寫入 Flash 0x${hex8(addr)},但 Flash 未解鎖或未設定 PG`, addr);
    if (size !== 2) throw new Fault('Flash 只能以 16 位元寫入', addr);
    const ok = this.flash[2][i] === 0xFFFF || val === 0;
    if (ok) this.flash[2][i] = val;
    else this.log('warn', 'flash-pg', `寫入未抹除的 Flash 0x${hex8(addr)} (PGERR)`);
    this.flashCtl.programmed(ok);
    this.codeChanged = true;
  }
  findPeriph(addr, isWrite) {
    let p = this.pages.get(addr >>> 10);
    if (!p && (addr >>> 12) === 0xE000E) p = this.ppb;
    if (!p) {
      const apb = addr >= 0x40000000 && addr < 0x40018000;
      if (!apb) throw new Fault(`${isWrite ? '寫入' : '讀取'}無效位址 0x${hex8(addr)}`, addr);
      this.log('warn', 'res' + (addr >>> 10), `存取不存在的周邊位址 0x${hex8(addr)}(這顆晶片沒有此周邊)`);
      return null;
    }
    if (p.gate && !this.rcc.enabled(p.gate[0], p.gate[1])) {
      this.log('warn', 'clk' + p.name, `${p.name} 的時脈尚未在 RCC 開啟就被存取:寫入無效、讀取為 0`);
      return null;
    }
    return p;
  }
  /** 無副作用讀取,供 UI 使用;無法讀取時回傳 null */
  peek(addr, size) {
    addr = (addr & ~(size - 1)) >>> 0;
    const m = this.region(addr);
    if (m) return m[size][this.off >> (size >> 1)];
    const p = this.pages.get(addr >>> 10) || ((addr >>> 12) === 0xE000E ? this.ppb : null);
    if (!p) return null;
    const w = p.read(addr - p.base & ~3, true) >>> 0, sh = (addr & 3) * 8;
    return size === 4 ? w : size === 2 ? (w >>> sh) & 0xFFFF : (w >>> sh) & 0xFF;
  }
  checkWatch(addr, size, isWrite, val) {
    for (const w of this.watchpoints) {
      if (addr < w.addr + w.size && addr + size > w.addr && (isWrite ? w.w : w.r)) {
        this.stop('watch', `監看點 0x${hex8(w.addr)}:${isWrite ? `寫入 0x${(val >>> 0).toString(16)}` : '讀取'}(PC 0x${hex8(this.cpu.r[15])})`);
      }
    }
  }

  // ---- 時間與中斷 ----
  sync() {
    const n = this.accum;
    if (!n) return;
    this.accum = 0;
    this.cycles += n;
    this.time += n / this.rcc.hclk;
    for (const p of this.timed) p.tick(n);
  }
  afterAccess() { this.updateIrq(); this.reschedule(); }
  reschedule() {
    let d = Infinity;
    for (const p of this.timed) { const x = p.next(); if (x < d) d = x; }
    this.deadline = d;
  }
  updateIrq() {
    let lv = 0;
    for (const p of this.irqSources) lv |= p.irq();
    const old = this.irqLevel;
    this.irqLevel = lv;
    if (!lv) return;
    const c = this.cpu;
    for (let i = 0; i < 32; i++) {
      const b = 1 << i;
      if ((lv & b) && (!(old & b) || !c.active[16 + i])) c.setPending(16 + i);
    }
  }
  onClockChange(rcc) {
    if (!this.ready) return;
    if (rcc.sysclk > 48e6) this.log('warn', 'oc', `SYSCLK 設為 ${rcc.sysclk / 1e6} MHz,超過 STM32F030 的 48 MHz 上限`);
    if (rcc.sysclk > 24e6 && !(this.flashCtl.v[0] & 1)) this.log('warn', 'ws', 'SYSCLK 超過 24 MHz 但 Flash 等待週期 (LATENCY) 為 0,真實硬體可能當機');
  }
  peripheralReset(reg, val) {
    for (const p of this.list) if (p.gate && p.gate[2] === reg && (val >>> p.gate[1]) & 1) p.reset();
  }

  // ---- 腳位 ----
  timerPin(port, pin) {
    for (const t of TIM_PINS) {
      if (t[0] === port && t[1] === pin && this.gpio[port].af(pin) === t[2]) return this.tim[t[3]].output(t[4]);
    }
    return null;
  }
  uartRouted(u, dir) { return UART_PINS[u.name][dir].some(([p, n, af]) => this.gpio[p].mode(n) === 2 && this.gpio[p].af(n) === af); }
  onUartTx(u, byte) {
    if (!this.uartRouted(u, 'tx')) {
      this.log('warn', u.name + 'txpin', `${u.name} 正在傳送,但沒有腳位設為該 USART 的 TX 複用功能,資料不會出現在線上`);
      return;
    }
    this.hooks.uart(u.name, byte);
  }
  sendUart(name, bytes) {
    this.sync();
    for (const b of bytes) this[name.toLowerCase()].receive(b);
    this.afterAccess();
  }
  setPin(port, pin, val) { this.sync(); this.gpio[port].setExt(pin, val); this.afterAccess(); }
  analog(ch) { return ch === 16 ? 1775 : ch === 17 ? 1526 : Math.max(0, Math.min(4095, Math.round(this.adcIn[ch] / 3.3 * 4095))); }

  // ---- 除錯事件 ----
  onHardFault(f) {
    this.log('error', 'hf' + f.pc, `HardFault:${f.reason}(PC 0x${hex8(f.pc)})`);
    if (this.haltOnFault) this.stop('fault', `HardFault:${f.reason}`);
  }
  onBkpt(imm, pc) {
    if (imm !== 0xAB) { this.stop('bkpt', `執行到 BKPT #${imm}`); return 1; }
    // ARM semihosting
    const r = this.cpu.r, arg = r[1];
    const str = (a, max) => { const out = []; for (let i = 0; i < max; i++) { const b = this.peek(a + i, 1); if (b === null) break; out.push(b); } return out; };
    switch (r[0]) {
      case 3: this.hooks.semihost([this.peek(arg, 1)]); break;
      case 4: { const s = str(arg, 4096); const e = s.indexOf(0); this.hooks.semihost(e < 0 ? s : s.slice(0, e)); break; }
      case 5: this.hooks.semihost(str(this.peek(arg + 4, 4), Math.min(65536, this.peek(arg + 8, 4)))); r[0] = 0; break;
      case 1: r[0] = 1; break;                  // SYS_OPEN
      case 0x18: case 0x20:
        this.exitCode = r[0] === 0x18 && arg === 0x20026 ? 0 : r[0] === 0x20 ? this.peek(arg + 4, 4) : arg;
        this.stop('exit', `韌體以 semihosting 結束 (code ${this.exitCode})`);
        break;
      default: this.log('warn', 'semi' + r[0], `不支援的 semihosting 呼叫 0x${r[0].toString(16)}`); r[0] = 0xFFFFFFFF;
    }
    return 1;
  }

  // ---- 執行 ----
  /** 累積週期。不可寫成 accum += cpu.step():step() 途中可能 sync() 而把 accum 歸零,舊值會被重複計算 */
  advance(n) { this.accum += n; }
  get now() { return this.cycles + this.accum; }
  /** 處理到期事件、重置要求與中斷;每道指令之前呼叫 */
  poll() {
    if (this.accum >= this.deadline) { this.sync(); this.updateIrq(); this.reschedule(); }
    if (this.resetReq) {
      const q = this.resetReq;
      this.log('warn', 'rst' + this.now, `系統重置:${q.why}`);
      this.warmReset(q.bit);
      this.hooks.reset(q.kind);
    }
    if (this.cpu.irqCheck) this.advance(this.cpu.service());
  }
  /** 執行約 budget 個週期;遇到停止條件時回傳 stopReason。
   *  cont=true 表示接續上一次 run(),起始位址上的中斷點仍然有效 */
  run(budget, until, cont) {
    const end = this.now + Math.ceil(budget), cpu = this.cpu, bps = this.breakpoints;
    let skip = cont ? -1 : cpu.r[15];
    this.stopReason = null;
    while (this.now < end) {
      this.poll();
      if (cpu.lockup) { this.stop('lockup', `CPU Lockup:${cpu.lockup}`); break; }
      if (cpu.sleeping) {
        this.accum += Math.max(1, Math.min(this.deadline - this.accum, end - this.now));
        continue;
      }
      const pc = cpu.r[15];
      if (pc !== skip) {
        if (bps.size && bps.has(pc)) { this.stop('break', `中斷點 0x${hex8(pc)}`); break; }
        if (until && until(pc)) { this.stop('step', ''); break; }
      }
      skip = -1;
      this.advance(cpu.step());
      if (this.stopReason) break;
    }
    this.sync(); this.updateIrq(); this.reschedule();
    return this.stopReason;
  }
  /** 單步執行一道指令。休眠中則推進到下一個事件 */
  stepOne() {
    const cpu = this.cpu;
    this.stopReason = null;
    this.poll();
    if (cpu.lockup) this.stop('lockup', `CPU Lockup:${cpu.lockup}`);
    else if (cpu.sleeping) {
      if (this.deadline === Infinity) this.stop('sleep', 'CPU 休眠中,沒有任何已排程的事件可以喚醒');
      else { this.accum = this.deadline; this.poll(); }
    } else this.advance(cpu.step());
    this.sync(); this.updateIrq(); this.reschedule();
    return this.stopReason;
  }
}
