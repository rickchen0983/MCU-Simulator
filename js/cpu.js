'use strict';
/*
 * ARMv6-M (Cortex-M0) 核心:指令執行、例外進出、NVIC 優先權。
 * 不依賴 DOM。記憶體存取一律經由 bus(見 machine.js)。
 */
class Fault {
  constructor(reason, addr) { this.reason = reason; this.addr = addr; }
}

const EXC = { RESET: 1, NMI: 2, HARDFAULT: 3, SVC: 11, PENDSV: 14, SYSTICK: 15, IRQ0: 16 };
const NUM_EXC = 48;

class CortexM0 {
  constructor(bus) {
    this.bus = bus;
    this.r = new Uint32Array(16);        // r[15] 固定為「目前指令位址」
    this.pend = new Uint8Array(NUM_EXC);
    this.active = new Uint8Array(NUM_EXC);
    this.enable = new Uint8Array(NUM_EXC);
    this.prio = new Int16Array(NUM_EXC);
    this.clear();
  }

  clear() {
    this.r.fill(0);
    this.N = this.Z = this.C = this.V = 0;
    this.T = 1;
    this.ipsr = 0;
    this.primask = 0;
    this.spsel = 0;            // CONTROL.SPSEL
    this.otherSp = 0;          // 目前未使用的那個堆疊指標
    this.pend.fill(0);
    this.active.fill(0);
    this.enable.fill(0);
    this.enable.fill(1, 0, 16);
    this.prio.fill(0);
    this.prio[EXC.RESET] = -3; this.prio[EXC.NMI] = -2; this.prio[EXC.HARDFAULT] = -1;
    this.sleeping = 0;         // 0 執行中, 1 WFI, 2 WFE
    this.event = 0;
    this.scr = 0;
    this.lockup = null;
    this.irqCheck = true;
    this.tailChain = false;
    this.lastFault = null;
    this.calls = [];           // 影子呼叫堆疊,供 UI 與 Step Out 使用
    this.instrs = 0;
  }

  reset() {
    this.clear();
    try {
      this.r[13] = this.bus.read(0, 4) & ~3;
      const v = this.bus.read(4, 4);
      this.T = v & 1;
      this.r[14] = 0xFFFFFFFF;
      this.r[15] = v & ~1;
    } catch (e) {
      if (!(e instanceof Fault)) throw e;
      this.lockup = '無法讀取向量表';
    }
  }

  // ---- 狀態暫存器 ----
  get xpsr() {
    return ((this.N << 31) | (this.Z << 30) | (this.C << 29) | (this.V << 28) | (this.T << 24) | this.ipsr) >>> 0;
  }
  setFlags(v) { this.N = v >>> 31; this.Z = (v >>> 30) & 1; this.C = (v >>> 29) & 1; this.V = (v >>> 28) & 1; }
  get msp() { return this.spsel ? this.otherSp : this.r[13]; }
  get psp() { return this.spsel ? this.r[13] : this.otherSp; }
  setSpsel(s) {
    if (s === this.spsel) return;
    const t = this.r[13]; this.r[13] = this.otherSp; this.otherSp = t;
    this.spsel = s;
  }

  // ---- 例外 ----
  execPrio(ignorePrimask) {
    let p = 256;
    for (let i = 2; i < NUM_EXC; i++) if (this.active[i] && this.prio[i] < p) p = this.prio[i];
    if (this.primask && !ignorePrimask && p > 0) p = 0;
    return p;
  }
  /** 找出優先權最高、且足以搶占的待處理例外;沒有則回傳 0 */
  nextPending(ignorePrimask) {
    let best = 0, bp = this.execPrio(ignorePrimask);
    for (let i = 2; i < NUM_EXC; i++) {
      if (this.pend[i] && this.enable[i] && this.prio[i] < bp) { best = i; bp = this.prio[i]; }
    }
    return best;
  }
  setPending(n) {
    if (this.pend[n]) return;
    this.pend[n] = 1;
    this.irqCheck = true;
    if (this.scr & 0x10) this.event = 1;     // SEVONPEND
  }
  clearPending(n) { this.pend[n] = 0; }

  /** 檢查待處理例外,回傳消耗的週期 */
  service() {
    this.irqCheck = false;
    if (this.sleeping) {
      if (this.nextPending(true) || (this.sleeping === 2 && this.event)) {
        if (this.sleeping === 2) this.event = 0;
        this.sleeping = 0;
      } else return 0;
    }
    const n = this.nextPending(false);
    if (!n) { this.tailChain = false; return 0; }
    return this.enterException(n, this.r[15]);
  }

  enterException(n, retAddr) {
    const r = this.r;
    const cost = this.tailChain ? 6 : 16;
    this.tailChain = false;
    const sp = r[13];
    const align = (sp >>> 2) & 1;
    const fp = ((sp - 0x20) & ~7) >>> 0;
    try {
      const b = this.bus;
      b.write(fp, 4, r[0]); b.write(fp + 4, 4, r[1]); b.write(fp + 8, 4, r[2]); b.write(fp + 12, 4, r[3]);
      b.write(fp + 16, 4, r[12]); b.write(fp + 20, 4, r[14]); b.write(fp + 24, 4, retAddr);
      b.write(fp + 28, 4, (this.xpsr | (align << 9)) >>> 0);
      r[13] = fp;
      const lr = this.ipsr ? 0xFFFFFFF1 : this.spsel ? 0xFFFFFFFD : 0xFFFFFFF9;
      this.setSpsel(0);
      this.ipsr = n;
      this.pend[n] = 0;
      this.active[n] = 1;
      this.event = 1;
      r[14] = lr;
      const v = b.read(n * 4, 4);
      this.T = v & 1;
      r[15] = v & ~1;
      this.pushCall(retAddr, sp, n);
    } catch (e) {
      if (!(e instanceof Fault)) throw e;
      // 壓堆疊或取向量時再出錯:HardFault 也無法進入,視為 lockup
      this.lastFault = { reason: e.reason, addr: e.addr, pc: retAddr };
      this.lockup = `進入例外 ${n} 時存取失敗:${e.reason}`;
    }
    this.irqCheck = true;
    return cost;
  }

  exceptionReturn(val) {
    const r = this.r, n = this.ipsr;
    const code = val & 0xF;
    let others = 0;
    for (let i = 2; i < NUM_EXC; i++) if (i !== n && this.active[i]) others++;
    const toHandler = code === 1;
    if ((val >>> 4) !== 0xFFFFFFF || (code !== 1 && code !== 9 && code !== 0xD) || toHandler !== (others > 0)) {
      throw new Fault(`無效的 EXC_RETURN 值 0x${hex8(val)}`, val);
    }
    const usePsp = code === 0xD;
    const fp = (usePsp ? this.psp : this.msp) & ~3;
    const b = this.bus, f = [];
    for (let i = 0; i < 8; i++) f.push(b.read((fp + i * 4) >>> 0, 4));
    const psr = f[7];
    if (toHandler !== ((psr & 0x3F) !== 0)) throw new Fault('EXC_RETURN 與堆疊中的 IPSR 不一致', fp);
    this.active[n] = 0;
    this.setSpsel(usePsp ? 1 : 0);
    r[0] = f[0]; r[1] = f[1]; r[2] = f[2]; r[3] = f[3]; r[12] = f[4]; r[14] = f[5];
    r[13] = (fp + 0x20) | ((psr >>> 7) & 4);
    this.setFlags(psr);
    this.T = (psr >>> 24) & 1;
    this.ipsr = psr & 0x3F;
    this.npc = f[6] & ~1;
    this.event = 1;
    this.irqCheck = true;
    this.popCall(this.npc, r[13]);
    if (!this.ipsr && (this.scr & 2)) this.sleeping = 1;    // SLEEPONEXIT
    if (this.nextPending(false)) { this.tailChain = true; return 0; }
    return 10;
  }

  // ---- 影子呼叫堆疊 ----
  pushCall(ret, sp, exc) {
    if (this.calls.length >= 256) this.calls.shift();
    this.calls.push({ ret: ret >>> 0, sp, exc, target: this.r[15], from: ret >>> 0 });
  }
  popCall(target, sp) {
    for (let i = this.calls.length - 1; i >= 0; i--) {
      if (this.calls[i].ret === target && sp >= this.calls[i].sp) { this.calls.length = i; return; }
    }
  }

  // ---- ALU ----
  add(a, b, c) {
    const u = a + b + c, r = u >>> 0;
    this.N = r >>> 31; this.Z = r === 0 ? 1 : 0;
    this.C = u > 0xFFFFFFFF ? 1 : 0;
    this.V = ((a ^ r) & (b ^ r)) >>> 31;
    return r;
  }
  sub(a, b) { return this.add(a, ~b >>> 0, 1); }
  nz(v) { v >>>= 0; this.N = v >>> 31; this.Z = v === 0 ? 1 : 0; return v; }
  lsl(v, n) {
    if (n === 0) return v;
    if (n > 32) { this.C = 0; return 0; }
    this.C = (v >>> (32 - n)) & 1;
    return n === 32 ? 0 : (v << n) >>> 0;
  }
  lsr(v, n) {
    if (n === 0) return v;
    if (n > 32) { this.C = 0; return 0; }
    this.C = (v >>> (n - 1)) & 1;
    return n === 32 ? 0 : v >>> n;
  }
  asr(v, n) {
    if (n === 0) return v;
    if (n > 31) { this.C = v >>> 31; return this.C ? 0xFFFFFFFF : 0; }
    this.C = (v >>> (n - 1)) & 1;
    return ((v | 0) >> n) >>> 0;
  }
  cond(c) {
    let r;
    switch (c >> 1) {
      case 0: r = this.Z; break;
      case 1: r = this.C; break;
      case 2: r = this.N; break;
      case 3: r = this.V; break;
      case 4: r = this.C && !this.Z; break;
      case 5: r = this.N === this.V; break;
      case 6: r = !this.Z && this.N === this.V; break;
      default: return true;
    }
    return (c & 1) ? !r : !!r;
  }

  /** BX / BLX / POP PC 共用的跳躍:處理 EXC_RETURN 與 Thumb 位元 */
  branchX(v) {
    if (this.ipsr && (v >>> 28) === 0xF) return this.exceptionReturn(v);
    this.T = v & 1;                       // T=0 時,下一道指令會觸發 HardFault
    this.npc = (v & ~1) >>> 0;
    return 0;
  }

  /** 執行一道指令,回傳週期數 */
  step() {
    const pc = this.r[15];
    try {
      if (!this.T) throw new Fault('試圖以 ARM 狀態執行 (函式位址最低位元為 0)', pc);
      const op = this.bus.fetch(pc);
      this.npc = pc + 2;
      const cyc = this.exec(op, pc);
      this.r[15] = this.npc;
      this.instrs++;
      return cyc;
    } catch (e) {
      if (!(e instanceof Fault)) throw e;
      this.lastFault = { reason: e.reason, addr: e.addr, pc };
      if (this.execPrio(true) <= -1) {
        this.lockup = `HardFault/NMI 處理期間再次發生錯誤:${e.reason}`;
        return 1;
      }
      this.bus.onHardFault(this.lastFault);
      return this.enterException(EXC.HARDFAULT, pc);
    }
  }

  exec(op, pc) {
    const r = this.r, b = this.bus;
    const d = op & 7, n = (op >> 3) & 7, m = (op >> 6) & 7;
    const d8 = (op >> 8) & 7, imm8 = op & 0xFF, imm5 = (op >> 6) & 31;
    switch (op >> 11) {
      case 0x00: r[d] = this.nz(this.lsl(r[n], imm5)); return 1;
      case 0x01: r[d] = this.nz(this.lsr(r[n], imm5 || 32)); return 1;
      case 0x02: r[d] = this.nz(this.asr(r[n], imm5 || 32)); return 1;
      case 0x03:
        switch ((op >> 9) & 3) {
          case 0: r[d] = this.add(r[n], r[m], 0); break;
          case 1: r[d] = this.sub(r[n], r[m]); break;
          case 2: r[d] = this.add(r[n], m, 0); break;
          default: r[d] = this.sub(r[n], m);
        }
        return 1;
      case 0x04: r[d8] = this.nz(imm8); return 1;
      case 0x05: this.sub(r[d8], imm8); return 1;
      case 0x06: r[d8] = this.add(r[d8], imm8, 0); return 1;
      case 0x07: r[d8] = this.sub(r[d8], imm8); return 1;
      case 0x08: return (op & 0x400) ? this.execSpecial(op, pc) : this.execAlu((op >> 6) & 15, d, n);
      case 0x09: r[d8] = b.read((((pc + 4) & ~3) >>> 0) + imm8 * 4, 4); return 2;
      case 0x0A: case 0x0B: {
        const a = (r[n] + r[m]) >>> 0;
        switch ((op >> 9) & 7) {
          case 0: b.write(a, 4, r[d]); break;
          case 1: b.write(a, 2, r[d] & 0xFFFF); break;
          case 2: b.write(a, 1, r[d] & 0xFF); break;
          case 3: r[d] = (b.read(a, 1) << 24) >> 24; break;
          case 4: r[d] = b.read(a, 4); break;
          case 5: r[d] = b.read(a, 2); break;
          case 6: r[d] = b.read(a, 1); break;
          default: r[d] = (b.read(a, 2) << 16) >> 16;
        }
        return 2;
      }
      case 0x0C: b.write((r[n] + imm5 * 4) >>> 0, 4, r[d]); return 2;
      case 0x0D: r[d] = b.read((r[n] + imm5 * 4) >>> 0, 4); return 2;
      case 0x0E: b.write((r[n] + imm5) >>> 0, 1, r[d] & 0xFF); return 2;
      case 0x0F: r[d] = b.read((r[n] + imm5) >>> 0, 1); return 2;
      case 0x10: b.write((r[n] + imm5 * 2) >>> 0, 2, r[d] & 0xFFFF); return 2;
      case 0x11: r[d] = b.read((r[n] + imm5 * 2) >>> 0, 2); return 2;
      case 0x12: b.write((r[13] + imm8 * 4) >>> 0, 4, r[d8]); return 2;
      case 0x13: r[d8] = b.read((r[13] + imm8 * 4) >>> 0, 4); return 2;
      case 0x14: r[d8] = ((pc + 4) & ~3) + imm8 * 4; return 1;
      case 0x15: r[d8] = r[13] + imm8 * 4; return 1;
      case 0x16: case 0x17: return this.execMisc(op, pc);
      case 0x18: {                                  // STM Rn!, {...}
        if (!imm8) throw new Fault('STM 暫存器清單為空', pc);
        let a = r[d8], cnt = 0;
        for (let i = 0; i < 8; i++) if (imm8 & (1 << i)) { b.write(a, 4, r[i]); a = (a + 4) >>> 0; cnt++; }
        r[d8] = a;
        return 1 + cnt;
      }
      case 0x19: {                                  // LDM Rn{!}, {...}
        if (!imm8) throw new Fault('LDM 暫存器清單為空', pc);
        let a = r[d8];
        const vals = [];
        for (let i = 0; i < 8; i++) if (imm8 & (1 << i)) { vals.push(i, b.read(a, 4)); a = (a + 4) >>> 0; }
        for (let i = 0; i < vals.length; i += 2) r[vals[i]] = vals[i + 1];
        if (!(imm8 & (1 << d8))) r[d8] = a;
        return 1 + vals.length / 2;
      }
      case 0x1A: case 0x1B: {
        const c = (op >> 8) & 15;
        if (c === 14) throw new Fault('執行到 UDF (未定義) 指令', pc);
        if (c === 15) {                             // SVC
          if (this.prio[EXC.SVC] >= this.execPrio(false)) throw new Fault('SVC 優先權不足,升級為 HardFault', pc);
          this.setPending(EXC.SVC);
          return 1;
        }
        if (!this.cond(c)) return 1;
        this.npc = (pc + 4 + ((imm8 << 24) >> 23)) >>> 0;
        return 3;
      }
      case 0x1C: this.npc = (pc + 4 + ((op << 21) >> 20)) >>> 0; return 3;
      case 0x1E: return this.exec32(op, b.fetch(pc + 2), pc);
      default: throw new Fault(`未定義的指令 0x${op.toString(16)}`, pc);
    }
  }

  execAlu(o, d, m) {
    const r = this.r, a = r[d], v = r[m];
    switch (o) {
      case 0: r[d] = this.nz(a & v); break;
      case 1: r[d] = this.nz(a ^ v); break;
      case 2: r[d] = this.nz(this.lsl(a, v & 0xFF)); break;
      case 3: r[d] = this.nz(this.lsr(a, v & 0xFF)); break;
      case 4: r[d] = this.nz(this.asr(a, v & 0xFF)); break;
      case 5: r[d] = this.add(a, v, this.C); break;
      case 6: r[d] = this.add(a, ~v >>> 0, this.C); break;
      case 7: {
        const s = v & 0xFF;
        let x = a;
        if (s) { const k = s & 31; if (k) x = ((a >>> k) | (a << (32 - k))) >>> 0; this.C = x >>> 31; }
        r[d] = this.nz(x); break;
      }
      case 8: this.nz(a & v); break;
      case 9: r[d] = this.add(~v >>> 0, 0, 1); break;
      case 10: this.sub(a, v); break;
      case 11: this.add(a, v, 0); break;
      case 12: r[d] = this.nz(a | v); break;
      case 13: r[d] = this.nz(Math.imul(a, v)); break;
      case 14: r[d] = this.nz(a & ~v); break;
      default: r[d] = this.nz(~v);
    }
    return 1;
  }

  execSpecial(op, pc) {
    const r = this.r;
    const m = (op >> 3) & 15, d = (op & 7) | ((op >> 4) & 8);
    const val = m === 15 ? (pc + 4) >>> 0 : r[m];
    switch ((op >> 8) & 3) {
      case 0: case 2: {                             // ADD / MOV (不影響旗標)
        const isAdd = !(op & 0x200);
        const res = isAdd ? ((d === 15 ? pc + 4 : r[d]) + val) >>> 0 : val;
        if (d === 15) { this.npc = (res & ~1) >>> 0; return 3; }
        r[d] = d === 13 ? res & ~3 : res;
        return 1;
      }
      case 1: this.sub(d === 15 ? (pc + 4) >>> 0 : r[d], val); return 1;
      default:
        if (op & 0x80) {                            // BLX
          const ret = (pc + 2) >>> 0;
          r[14] = ret | 1;
          this.T = val & 1;
          this.npc = (val & ~1) >>> 0;
          this.pushCall(ret, r[13], 0);
          this.calls[this.calls.length - 1].target = this.npc;
          return 3;
        } else {
          const extra = this.branchX(val);
          if (!extra && !this.tailChain) this.popCall(this.npc, r[13]);
          return 3 + extra;
        }
    }
  }

  execMisc(op, pc) {
    const r = this.r, b = this.bus;
    const d = op & 7, m = (op >> 3) & 7;
    switch ((op >> 8) & 15) {
      case 0:
        r[13] = (op & 0x80) ? r[13] - (op & 0x7F) * 4 : r[13] + (op & 0x7F) * 4;
        return 1;
      case 2:
        switch ((op >> 6) & 3) {
          case 0: r[d] = (r[m] << 16) >> 16; break;
          case 1: r[d] = (r[m] << 24) >> 24; break;
          case 2: r[d] = r[m] & 0xFFFF; break;
          default: r[d] = r[m] & 0xFF;
        }
        return 1;
      case 4: case 5: {                             // PUSH
        const list = (op & 0xFF) | ((op & 0x100) << 6);
        if (!list) throw new Fault('PUSH 暫存器清單為空', pc);
        let cnt = 0;
        for (let i = 0; i < 15; i++) if (list & (1 << i)) cnt++;
        const base = (r[13] - cnt * 4) >>> 0;
        let a = base;
        for (let i = 0; i < 15; i++) if (list & (1 << i)) { b.write(a, 4, r[i]); a += 4; }
        r[13] = base;
        return 1 + cnt;
      }
      case 6:
        if ((op & 0xFFEF) === 0xB662) {             // CPSIE/CPSID i
          this.primask = (op >> 4) & 1;
          this.irqCheck = true;
          return 1;
        }
        break;
      case 10: {
        const v = r[m];
        switch ((op >> 6) & 3) {
          case 0: r[d] = (v >>> 24) | ((v >>> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); return 1;
          case 1: r[d] = ((v >>> 8) & 0x00FF00FF) | ((v << 8) & 0xFF00FF00); return 1;
          case 3: r[d] = (((v & 0xFF) << 24) >> 16) | ((v >>> 8) & 0xFF); return 1;
        }
        break;
      }
      case 12: case 13: {                           // POP
        if (!(op & 0x1FF)) throw new Fault('POP 暫存器清單為空', pc);
        let a = r[13], cnt = 0;
        const vals = [];
        for (let i = 0; i < 8; i++) if (op & (1 << i)) { vals.push(i, b.read(a, 4)); a = (a + 4) >>> 0; cnt++; }
        let target = 0;
        if (op & 0x100) { target = b.read(a, 4); a = (a + 4) >>> 0; cnt++; }
        for (let i = 0; i < vals.length; i += 2) r[vals[i]] = vals[i + 1];
        r[13] = a;
        if (op & 0x100) {
          const extra = this.branchX(target);
          if (!extra && !this.tailChain) this.popCall(this.npc, r[13]);
          return 3 + cnt + extra;
        }
        return 1 + cnt;
      }
      case 14: return b.onBkpt(op & 0xFF, pc);
      case 15:
        if (op & 15) break;                         // IT 在 ARMv6-M 不存在
        switch ((op >> 4) & 15) {
          case 2: if (this.event) this.event = 0; else { this.sleeping = 2; this.irqCheck = true; } return 2;
          case 3: this.sleeping = 1; this.irqCheck = true; return 2;
          case 4: this.event = 1; return 1;
          default: return 1;                        // NOP / YIELD / 保留提示
        }
    }
    throw new Fault(`未定義的指令 0x${op.toString(16)}`, pc);
  }

  exec32(op, op2, pc) {
    const r = this.r;
    this.npc = (pc + 4) >>> 0;
    if ((op2 & 0xD000) === 0xD000) {                // BL
      const s = (op >> 10) & 1, i1 = ~((op2 >> 13) ^ s) & 1, i2 = ~((op2 >> 11) ^ s) & 1;
      const off = ((s ? -1 : 0) << 24) | (i1 << 23) | (i2 << 22) | ((op & 0x3FF) << 12) | ((op2 & 0x7FF) << 1);
      r[14] = this.npc | 1;
      const ret = this.npc;
      this.npc = (pc + 4 + off) >>> 0;
      this.pushCall(ret, r[13], 0);
      this.calls[this.calls.length - 1].target = this.npc;
      return 4;
    }
    if ((op & 0xFFE0) === 0xF380 && (op2 & 0xFF00) === 0x8800) {       // MSR
      const v = r[op & 15], sys = op2 & 0xFF;
      if (sys <= 3) this.setFlags(v);
      else if (sys === 8) { if (this.spsel) this.otherSp = (v & ~3) >>> 0; else r[13] = v & ~3; }
      else if (sys === 9) { if (this.spsel) r[13] = v & ~3; else this.otherSp = (v & ~3) >>> 0; }
      else if (sys === 16) { this.primask = v & 1; this.irqCheck = true; }
      else if (sys === 20 && !this.ipsr) this.setSpsel((v >> 1) & 1);
      return 4;
    }
    if (op === 0xF3EF && (op2 & 0xF000) === 0x8000) {                  // MRS
      const sys = op2 & 0xFF;
      let v = 0;
      if (sys <= 7) {
        if (sys & 1) v |= this.ipsr;
        if (!(sys & 4)) v |= this.xpsr & 0xF0000000;
      } else if (sys === 8) v = this.msp;
      else if (sys === 9) v = this.psp;
      else if (sys === 16) v = this.primask;
      else if (sys === 20) v = this.spsel << 1;
      r[(op2 >> 8) & 15] = v;
      return 4;
    }
    if (op === 0xF3BF && (op2 & 0xFF00) === 0x8F00 && ((op2 >> 4) & 15) >= 4 && ((op2 >> 4) & 15) <= 6) return 4;  // DSB/DMB/ISB
    throw new Fault(`未定義的 32 位元指令 0x${op.toString(16)} 0x${op2.toString(16).padStart(4, '0')} (Cortex-M0 不支援 Thumb-2)`, pc);
  }
}

function hex8(v) { return (v >>> 0).toString(16).padStart(8, '0'); }
