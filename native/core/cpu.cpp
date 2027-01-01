#include <utility>
#include "cpu.h"
#include "machine.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

#if defined(_MSC_VER)
#define FORCE_INLINE __forceinline
#else
#define FORCE_INLINE inline __attribute__((always_inline))
#endif

std::string hexN(u32 v, int w) { char b[12]; std::snprintf(b, sizeof b, "%0*x", w, v); return b; }
std::string hex8(u32 v) { char b[9]; std::snprintf(b, sizeof b, "%08x", v); return b; }

namespace {
enum Op : u8 {
    Undecoded, LslI, LsrI, AsrI, AddR, SubR, AddI, SubI, MovI, CmpI,
    And, Eor, LslR, LsrR, AsrR, AdcR, Sbc, Ror, Tst, Rsb, Cmp, Cmn, Orr, Mul, Bic, Mvn,
    AddHi, CmpHi, MovHi, AddPc, MovPc, Bx, Blx, LdrLit,
    StrR, StrhR, StrbR, LdrsbR, LdrR, LdrhR, LdrbR, LdrshR,
    StrI, LdrI, StrbI, LdrbI, StrhI, LdrhI, Adr, AddSpI, SpAdj,
    Sxth, Sxtb, Uxth, Uxtb, Push, Pop, Cps, Rev, Rev16, Revsh, Bkpt, Hint,
    Stm, Ldm, Bcond, Svc, B, Bl, Msr, Mrs, Barrier, Udf, EmptyList, Undef16, Undef32,
    Cbz, It, CpsV7, Wide, WideFp        // ARMv7-M
};
int popcount(u32 v) { int n = 0; for (; v; v &= v - 1) n++; return n; }
}

// ---------------------------------------------------------------- 解碼
Insn Cpu::decode(u16 op, u16 op2, bool v7) {
    if (v7) {
        if (op >> 11 > 0x1C) {
            const u32 w = u32(op) << 16 | op2;
            Insn i;
            if ((w & 0xF800D000) == 0xF000D000) i = decode(op, op2);      // BL:與 ARMv6-M 相同
            else if ((w & 0xEC000E00) == 0xEC000A00) { i = decodeFp(w); i.op = WideFp; }
            else { i = decode32(w); i.op = Wide; }
            i.len = 4;
            return i;
        }
        if ((op & 0xF500) == 0xB100) return {Cbz, u8(op >> 11 & 1), u8(op & 7), 0, 4 + ((op >> 3 & 0x40u) | (op >> 2 & 0x3Eu))};
        if ((op & 0xFF00) == 0xBF00 && (op & 15)) return {It, 0, 0, 0, op & 0xFFu};
        if ((op & 0xFFE8) == 0xB660) return {CpsV7, u8(op >> 4 & 1), 0, 0, op & 3u};
    }
    const u8 d = op & 7, n = op >> 3 & 7, m = op >> 6 & 7, d8 = op >> 8 & 7;
    const u32 imm8 = op & 0xFF, imm5 = op >> 6 & 31;
    const Insn undef{Undef16, 0, 0, 0, op};
    auto mk = [](u8 o, u8 rd, u8 rn, u8 rm, u32 imm = 0) { return Insn{o, rd, rn, rm, imm}; };
    switch (op >> 11) {
    case 0: return mk(LslI, d, n, 0, imm5);
    case 1: return mk(LsrI, d, n, 0, imm5 ? imm5 : 32);
    case 2: return mk(AsrI, d, n, 0, imm5 ? imm5 : 32);
    case 3: {
        const u8 o = (op >> 9 & 1) ? (op >> 10 & 1 ? SubI : SubR) : (op >> 10 & 1 ? AddI : AddR);
        return mk(o, d, n, m, m);
    }
    case 4: return mk(MovI, d8, 0, 0, imm8);
    case 5: return mk(CmpI, 0, d8, 0, imm8);
    case 6: return mk(AddI, d8, d8, 0, imm8);
    case 7: return mk(SubI, d8, d8, 0, imm8);
    case 8: {
        if (!(op & 0x400)) return mk(u8(And + (op >> 6 & 15)), d, d, n);
        const u8 rm = op >> 3 & 15, rd = u8(d | (op >> 4 & 8));
        switch (op >> 8 & 3) {
        case 0: return mk(rd == 15 ? AddPc : AddHi, rd, rd, rm);
        case 1: return mk(CmpHi, 0, rd, rm);
        case 2: return mk(rd == 15 ? MovPc : MovHi, rd, 0, rm);
        default: return mk(op & 0x80 ? Blx : Bx, 0, 0, rm);
        }
    }
    case 9: return mk(LdrLit, d8, 0, 0, imm8 * 4);
    case 10: case 11: return mk(u8(StrR + (op >> 9 & 7)), d, n, m);
    case 12: return mk(StrI, d, n, 0, imm5 * 4);
    case 13: return mk(LdrI, d, n, 0, imm5 * 4);
    case 14: return mk(StrbI, d, n, 0, imm5);
    case 15: return mk(LdrbI, d, n, 0, imm5);
    case 16: return mk(StrhI, d, n, 0, imm5 * 2);
    case 17: return mk(LdrhI, d, n, 0, imm5 * 2);
    case 18: return mk(StrI, d8, 13, 0, imm8 * 4);
    case 19: return mk(LdrI, d8, 13, 0, imm8 * 4);
    case 20: return mk(Adr, d8, 0, 0, imm8 * 4);
    case 21: return mk(AddSpI, d8, 0, 0, imm8 * 4);
    case 22: case 23:
        switch (op >> 8 & 15) {
        case 0: return mk(SpAdj, 0, 0, 0, op & 0x80 ? u32(-i32((op & 0x7F) * 4)) : (op & 0x7Fu) * 4);
        case 2: return mk(u8(Sxth + (op >> 6 & 3)), d, 0, n);
        case 4: case 5: { const u32 l = imm8 | (op & 0x100u) << 6; return mk(l ? Push : EmptyList, 0, 0, u8(popcount(l)), l); }
        case 6: if ((op & 0xFFEF) == 0xB662) return mk(Cps, 0, 0, 0, op >> 4 & 1); break;
        case 10: { static const u8 t[] = {Rev, Rev16, 0, Revsh}; if (t[op >> 6 & 3]) return mk(t[op >> 6 & 3], d, 0, n); break; }
        case 12: case 13: return mk(op & 0x1FF ? Pop : EmptyList, 0, 0, u8(popcount(op & 0x1FF)), op & 0x1FF);
        case 14: return mk(Bkpt, 0, 0, 0, imm8);
        case 15: if (!(op & 15)) return mk(Hint, 0, 0, 0, op >> 4 & 15); break;
        }
        return undef;
    case 24: return mk(imm8 ? Stm : EmptyList, 0, d8, u8(popcount(imm8)), imm8);
    case 25: return mk(imm8 ? Ldm : EmptyList, 0, d8, u8(popcount(imm8)), imm8);
    case 26: case 27: {
        const u8 c = op >> 8 & 15;
        if (c == 14) return mk(Udf, 0, 0, 0);
        if (c == 15) return mk(Svc, 0, 0, 0, imm8);
        return mk(Bcond, c, 0, 0, u32(4 + i32(int8_t(imm8)) * 2));
    }
    case 28: return mk(B, 0, 0, 0, u32(4 + (i32(u32(op) << 21) >> 20)));
    case 30: {
        if ((op2 & 0xD000) == 0xD000) {
            const u32 s = op >> 10 & 1, i1 = ~((op2 >> 13) ^ s) & 1, i2 = ~((op2 >> 11) ^ s) & 1;
            return mk(Bl, 0, 0, 0, 4 + ((s ? 0xFF000000u : 0) | i1 << 23 | i2 << 22 | (op & 0x3FFu) << 12 | (op2 & 0x7FFu) << 1));
        }
        if ((op & 0xFFE0) == 0xF380 && (op2 & 0xFF00) == 0x8800) return mk(Msr, 0, op & 15, 0, op2 & 0xFF);
        if (op == 0xF3EF && (op2 & 0xF000) == 0x8000) return mk(Mrs, op2 >> 8 & 15, 0, 0, op2 & 0xFF);
        if (op == 0xF3BF && (op2 & 0xFF00) == 0x8F00 && (op2 >> 4 & 15) >= 4 && (op2 >> 4 & 15) <= 6) return mk(Barrier, 0, 0, 0);
        return mk(Undef32, 0, 0, 0, u32(op) << 16 | op2);
    }
    default: return undef;
    }
}

// ---------------------------------------------------------------- 狀態
void Cpu::clear() {
    std::memset(r, 0, sizeof r);
    N = Z = C = V = 0; T = 1; Q = GE = it = itSaved = 0;
    basepri = faultmask = npriv = fpca = prigroup = shcsr = cfsrReg = hfsr = mmfar = bfar = cpacr = fpcar = fpdscr = fpscr = 0;
    vtor = vtorReset; ccr = core == Core::M7 ? 0x40200 : 0x200; fpccr = 0xC0000000; s.fill(0);
    dirty = true; exOn = false; spin.pc = 1; prioChanged();
    primask = spsel = otherSp = scr = 0; ipsr = 0;
    std::memset(pend, 0, sizeof pend); std::memset(active, 0, sizeof active);
    std::memset(enable, 0, sizeof enable); std::memset(enable, 1, 16);
    if (v7) enable[4] = enable[5] = enable[6] = 0;
    for (int& p : prio) p = 0;
    prio[exc::Reset] = -3; prio[exc::NMI] = -2; prio[exc::HardFault] = -1;
    sleeping = Awake; event = false; irqCheck = true; tailChain = false;
    lockup.clear(); lastFault = {}; calls.clear(); instrs = 0;
}
void Cpu::reset() {
    clear();
    try {
        r[13] = bus.read(vtor, 4) & ~3u;
        const u32 v = bus.read(vtor + 4, 4);
        T = v & 1; r[14] = ~0u; r[15] = v & ~1u;
    } catch (const Fault&) { lockup = "無法讀取向量表"; }
}
void Cpu::setSpsel(u32 s) { if (s != spsel) { std::swap(r[13], otherSp); spsel = s; } }
void Cpu::attention() { irqCheck = true; dirty = true; bus.limit = 0; }
void Cpu::debugWrite(int n, u32 v) {
    if (n >= 0 && n < 13) r[n] = v;
    else switch (n) {
    case 13: r[13] = v & ~3u; break;
    case 14: r[14] = v; break;
    case 15: r[15] = v & ~1u; sleeping = Awake; lockup.clear(); it = itSaved = 0; exOn = false; break;
    case 16: setFlags(v); T = v >> 24 & 1; if (v7) { Q = v >> 27 & 1; GE = v >> 16 & 15; it = (v >> 25 & 3) | (v >> 8 & 0xFC); } break;
    case 17: (spsel ? otherSp : r[13]) = v & ~3u; break;
    case 18: (spsel ? r[13] : otherSp) = v & ~3u; break;
    case 20: npriv = v & 1; if (!ipsr) setSpsel(v >> 1 & 1); if (v7) fpca = v >> 2 & 1; break;
    case 21: primask = v & 1; break;
    case 22: if (v7) basepri = v & prioMask; break;
    case 23: if (v7) faultmask = v & 1; break;
    default: return;
    }
    attention();
}
void Cpu::setCore(Core c, int irqs) { core = c; v7 = c != Core::M0; numExc = 16 + irqs; prioMask = v7 ? 0xF0 : 0xC0; clear(); }

// ---------------------------------------------------------------- 例外
int Cpu::execPrio(bool ignorePrimask) const {
    int p = 256;
    for (int i = 2; i < numExc; i++) if (active[i] && group(i) < p) p = group(i);
    if (v7) {
        if (basepri && int(basepri & grpMask) < p) p = int(basepri & grpMask);
        if (faultmask && !ignorePrimask) return std::min(p, -1);
    }
    return primask && !ignorePrimask && p > 0 ? 0 : p;
}
int Cpu::nextPending(bool ignorePrimask) const {
    int best = 0, bp = 256; const int ep = execPrio(ignorePrimask);
    for (int i = 2; i < (maskIrq ? int(exc::PendSV) : numExc); i++) if (pend[i] && enable[i] && prio[i] < bp && group(i) < ep) { best = i; bp = prio[i]; }
    return best;
}
void Cpu::setPending(int n) {
    if (pend[n]) return;
    pend[n] = 1;
    if (scr & 0x10) event = true;
    attention();
}
int Cpu::service() {
    irqCheck = false;
    if (sleeping) {
        const bool mask = std::exchange(maskIrq, false), wake = nextPending(true) != 0;   // 單步時中斷仍可喚醒,只是先不進入
        maskIrq = mask;
        if (!wake && !(sleeping == Wfe && event)) return 0;
        if (sleeping == Wfe) event = false;
        sleeping = Awake;
    }
    const int n = nextPending(false);
    if (!n) { tailChain = false; return 0; }
    return enterException(n, r[15]);
}
int Cpu::enterException(int n, u32 ret) {
    const int cost = tailChain ? 6 : 16;
    tailChain = false;
    const bool useFp = fpca && (fpccr >> 31);
    const u32 sp = r[13], align = sp >> 2 & 1, fp = (sp - (useFp ? 0x68 : 0x20)) & ~7u;
    try {
        const u32 f[8] = {r[0], r[1], r[2], r[3], r[12], r[14], ret, xpsr() | align << 9};
        for (int i = 0; i < 8; i++) bus.write(fp + i * 4, 4, f[i]);
        if (useFp) {
            for (u32 i = 0; i < 16; i++) bus.write(fp + 0x20 + i * 4, 4, s[i]);
            bus.write(fp + 0x60, 4, fpscr);
            fpcar = fp + 0x20;
        }
        r[13] = fp;
        const u32 lr = (ipsr ? 0xFFFFFFF1 : spsel ? 0xFFFFFFFD : 0xFFFFFFF9) & (useFp ? ~0x10u : ~0u);
        fpca = it = 0; exOn = false;
        setSpsel(0);
        ipsr = n; pend[n] = 0; active[n] = 1; event = true;
        r[14] = lr;
        const u32 v = bus.read(vtor + u32(n) * 4, 4);
        T = v & 1; r[15] = v & ~1u;
        pushCall(ret, sp, r[15], n);
    } catch (const Fault& e) {
        lastFault = {e.reason, e.addr, ret, true};
        lockup = "進入例外 " + std::to_string(n) + " 時存取失敗:" + e.reason;
    }
    attention();
    return cost;
}
int Cpu::exceptionReturn(u32 raw) {
    const int n = ipsr;
    const bool useFp = v7 && !(raw & 0x10);
    const u32 val = v7 ? raw | 0x10 : raw, ipsrMask = v7 ? 0x1FF : 0x3F;
    const u32 code = val & 15;
    bool others = false;
    for (int i = 2; i < numExc; i++) if (i != n && active[i]) others = true;
    const bool toHandler = code == 1;
    if (val >> 4 != 0xFFFFFFF || (code != 1 && code != 9 && code != 13) || toHandler != others)
        throw Fault{"無效的 EXC_RETURN 值 0x" + hex8(raw), raw, cfsr::InvPc};
    const bool usePsp = code == 13;
    const u32 fp = (usePsp ? psp() : msp()) & ~3u;
    u32 f[8];
    for (int i = 0; i < 8; i++) f[i] = bus.read(fp + i * 4, 4);
    if (toHandler != ((f[7] & ipsrMask) != 0)) throw Fault{"EXC_RETURN 與堆疊中的 IPSR 不一致", fp, cfsr::InvPc};
    if (useFp) { for (u32 i = 0; i < 16; i++) s[i] = bus.read(fp + 0x20 + i * 4, 4); fpscr = bus.read(fp + 0x60, 4); }
    fpca = useFp; exOn = false;
    active[n] = 0;
    if (n != exc::NMI) faultmask = 0;
    setSpsel(usePsp);
    for (int i = 0; i < 4; i++) r[i] = f[i];
    r[12] = f[4]; r[14] = f[5];
    r[13] = (fp + (useFp ? 0x68 : 0x20)) | (f[7] >> 7 & 4);
    setFlags(f[7]); T = f[7] >> 24 & 1; ipsr = int(f[7] & ipsrMask);
    if (v7) { Q = f[7] >> 27 & 1; GE = f[7] >> 16 & 15; it = (f[7] >> 25 & 3) | (f[7] >> 8 & 0xFC); }
    npc = f[6] & ~1u;
    event = true;
    attention();
    popCall(npc, r[13]);
    if (!ipsr && (scr & 2)) sleeping = Wfi;                 // SLEEPONEXIT
    if (nextPending(false)) { tailChain = true; return 0; }
    return 10;
}

void Cpu::pushCall(u32 ret, u32 sp, u32 target, int e) {
    // 不經正常返回就離開的函式(如 libgcc 的 switch 輔助函式)會留下框架:堆疊已退回該處即為失效
    if (!e) while (!calls.empty() && !calls.back().exc && calls.back().sp <= sp) calls.pop_back();
    if (calls.size() >= 256) calls.erase(calls.begin(), calls.begin() + 128);
    calls.push_back({ret, sp, target, e});
}
void Cpu::popCall(u32 target, u32 sp) {
    for (size_t i = calls.size(); i-- > 0;)
        if (calls[i].ret == target && sp >= calls[i].sp) { calls.resize(i); return; }
}

// ---------------------------------------------------------------- 執行
bool Cpu::cond(int c) const {
    bool x;
    switch (c >> 1) {
    case 0: x = Z; break;
    case 1: x = C; break;
    case 2: x = N; break;
    case 3: x = V; break;
    case 4: x = C && !Z; break;
    case 5: x = N == V; break;
    case 6: x = !Z && N == V; break;
    default: return true;
    }
    return (c & 1) ? !x : x;
}
int Cpu::branchX(u32 v) {
    if (ipsr && v >> 28 == 0xF) return exceptionReturn(v);
    if (!(T = v & 1)) attention();                          // T=0:下一道指令觸發 HardFault
    npc = v & ~1u;
    return 0;
}
FORCE_INLINE int Cpu::exec(const Insn& i, u32 pc) {
    const u32 a = r[i.n], b = r[i.m];
    u32& d = r[i.d];
    switch (i.op) {
    case LslI: d = nz(lsl(a, i.imm)); return 1;
    case LsrI: d = nz(lsr(a, i.imm)); return 1;
    case AsrI: d = nz(asr(a, i.imm)); return 1;
    case AddR: d = add(a, b, 0); return 1;
    case SubR: d = add(a, ~b, 1); return 1;
    case AddI: d = add(a, i.imm, 0); return 1;
    case SubI: d = add(a, ~i.imm, 1); return 1;
    case MovI: d = nz(i.imm); return 1;
    case CmpI: add(a, ~i.imm, 1); return 1;

    case And: d = nz(a & b); return 1;
    case Eor: d = nz(a ^ b); return 1;
    case LslR: d = nz(lsl(a, b & 0xFF)); return 1;
    case LsrR: d = nz(lsr(a, b & 0xFF)); return 1;
    case AsrR: d = nz(asr(a, b & 0xFF)); return 1;
    case AdcR: d = add(a, b, C); return 1;
    case Sbc: d = add(a, ~b, C); return 1;
    case Ror: { u32 x = a; if (b & 0xFF) { const u32 k = b & 31; if (k) x = a >> k | a << (32 - k); C = x >> 31; } d = nz(x); return 1; }
    case Tst: nz(a & b); return 1;
    case Rsb: d = add(~b, 0, 1); return 1;
    case Cmp: add(a, ~b, 1); return 1;
    case Cmn: add(a, b, 0); return 1;
    case Orr: d = nz(a | b); return 1;
    case Mul: d = nz(a * b); return 1;
    case Bic: d = nz(a & ~b); return 1;
    case Mvn: d = nz(~b); return 1;

    case AddHi: { const u32 v = a + (i.m == 15 ? pc + 4 : b); d = i.d == 13 ? v & ~3u : v; return 1; }
    case MovHi: { const u32 v = i.m == 15 ? pc + 4 : b; d = i.d == 13 ? v & ~3u : v; return 1; }
    case CmpHi: add(i.n == 15 ? pc + 4 : a, ~(i.m == 15 ? pc + 4 : b), 1); return 1;
    case AddPc: npc = (pc + 4 + (i.m == 15 ? pc + 4 : b)) & ~1u; return 3;
    case MovPc: npc = (i.m == 15 ? pc + 4 : b) & ~1u; return 3;
    case Bx: {
        const int extra = branchX(i.m == 15 ? pc + 4 : b);
        if (!extra && !tailChain) popCall(npc, r[13]);
        return 3 + extra;
    }
    case Blx: {
        const u32 v = i.m == 15 ? pc + 4 : b;
        r[14] = (pc + 2) | 1;
        if (!(T = v & 1)) attention();
        npc = v & ~1u;
        pushCall(pc + 2, r[13], npc, 0);
        return 3;
    }
    case LdrLit: d = bus.read(((pc + 4) & ~3u) + i.imm, 4); return 2;

    case StrR: bus.write(a + b, 4, d); return 2;
    case StrhR: bus.write(a + b, 2, d & 0xFFFF); return 2;
    case StrbR: bus.write(a + b, 1, d & 0xFF); return 2;
    case LdrsbR: d = u32(i32(int8_t(bus.read(a + b, 1)))); return 2;
    case LdrR: d = bus.read(a + b, 4); return 2;
    case LdrhR: d = bus.read(a + b, 2); return 2;
    case LdrbR: d = bus.read(a + b, 1); return 2;
    case LdrshR: d = u32(i32(int16_t(bus.read(a + b, 2)))); return 2;
    case StrI: bus.write(a + i.imm, 4, d); return 2;
    case LdrI: d = bus.read(a + i.imm, 4); return 2;
    case StrbI: bus.write(a + i.imm, 1, d & 0xFF); return 2;
    case LdrbI: d = bus.read(a + i.imm, 1); return 2;
    case StrhI: bus.write(a + i.imm, 2, d & 0xFFFF); return 2;
    case LdrhI: d = bus.read(a + i.imm, 2); return 2;
    case Adr: d = ((pc + 4) & ~3u) + i.imm; return 1;
    case AddSpI: d = r[13] + i.imm; return 1;
    case SpAdj: r[13] += i.imm; return 1;

    case Sxth: d = u32(i32(int16_t(b))); return 1;
    case Sxtb: d = u32(i32(int8_t(b))); return 1;
    case Uxth: d = b & 0xFFFF; return 1;
    case Uxtb: d = b & 0xFF; return 1;
    case Rev: d = b >> 24 | (b >> 8 & 0xFF00) | (b << 8 & 0xFF0000) | b << 24; return 1;
    case Rev16: d = (b >> 8 & 0x00FF00FF) | (b << 8 & 0xFF00FF00); return 1;
    case Revsh: d = u32(i32(int16_t(b << 8 | (b >> 8 & 0xFF)))); return 1;
    case Push: {
        const u32 base = r[13] - i.m * 4u;
        u32 p = base;
        for (int k = 0; k < 15; k++) if (i.imm >> k & 1) { bus.write(p, 4, r[k]); p += 4; }
        r[13] = base;
        return 1 + i.m;
    }
    case Pop: {
        u32 v[9], p = r[13]; int c = 0;
        for (int k = 0; k < i.m; k++, p += 4) v[k] = bus.read(p, 4);
        for (int k = 0; k < 8; k++) if (i.imm >> k & 1) r[k] = v[c++];
        r[13] = p;
        if (!(i.imm & 0x100)) return 1 + i.m;
        const int extra = branchX(v[c]);
        if (!extra && !tailChain) popCall(npc, r[13]);
        return 3 + i.m + extra;
    }
    case Stm: {
        if (a & 3) throw Fault{"STM 的位址 0x" + hex8(a) + " 未對齊", a, cfsr::Unaligned};
        u32 p = a;
        for (int k = 0; k < 8; k++) if (i.imm >> k & 1) { bus.write(p, 4, r[k]); p += 4; }
        r[i.n] = p;
        return 1 + i.m;
    }
    case Ldm: {
        if (a & 3) throw Fault{"LDM 的位址 0x" + hex8(a) + " 未對齊", a, cfsr::Unaligned};
        u32 v[8], p = a; int c = 0;
        for (int k = 0; k < i.m; k++, p += 4) v[k] = bus.read(p, 4);
        for (int k = 0; k < 8; k++) if (i.imm >> k & 1) r[k] = v[c++];
        if (!(i.imm >> i.n & 1)) r[i.n] = p;
        return 1 + i.m;
    }
    case Cps: primask = i.imm; attention(); return 1;
    case Bkpt: return bus.onBkpt(i.imm, pc);
    case Hint:
        if (i.imm == 2) { if (event) event = false; else { sleeping = Wfe; attention(); } return 2; }
        if (i.imm == 3) { sleeping = Wfi; attention(); return 2; }
        if (i.imm == 4) event = true;
        return 1;
    case Bcond: if (!cond(i.d)) return 1; npc = pc + i.imm; if (v7 && i.imm >> 31) spinCheck(pc); return 3;
    case B: npc = pc + i.imm; if (v7 && i.imm >> 31) spinCheck(pc); return 3;
    case Bl:
        r[14] = (pc + 4) | 1;
        npc = pc + i.imm;
        pushCall(pc + 4, r[13], npc, 0);
        return 4;
    case Svc:
        if (group(exc::SVC) >= execPrio(false)) throw Fault{"SVC 優先權不足,升級為 HardFault", pc, 1u << 31};
        setPending(exc::SVC);
        return 1;
    case Msr: {
        npc = pc + 4;
        if (i.imm <= 3) setFlags(a);
        else if (i.imm == 8) (spsel ? otherSp : r[13]) = a & ~3u;
        else if (i.imm == 9) (spsel ? r[13] : otherSp) = a & ~3u;
        else if (i.imm == 16) { primask = a & 1; attention(); }
        else if (i.imm == 20 && !ipsr) setSpsel(a >> 1 & 1);
        return 4;
    }
    case Mrs: {
        npc = pc + 4;
        u32 v = 0;
        if (i.imm <= 7) { if (i.imm & 1) v |= u32(ipsr); if (!(i.imm & 4)) v |= xpsr() & 0xF0000000; }
        else if (i.imm == 8) v = msp();
        else if (i.imm == 9) v = psp();
        else if (i.imm == 16) v = primask;
        else if (i.imm == 20) v = spsel << 1;
        d = v;
        return 4;
    }
    case Barrier: npc = pc + 4; return 4;
    case Cbz: if ((a != 0) != (i.d != 0)) return 1; npc = pc + i.imm; return 3;
    case It: it = i.imm; return 1;
    case CpsV7:
        if (privileged()) { if (i.imm & 2) primask = i.d; if (i.imm & 1) { if (!i.d || execPrio(false) > -1) faultmask = i.d; } attention(); }
        return 1;
    case Wide: return exec32(i, pc);
    case WideFp: return execFp(i, pc);
    case Udf: throw Fault{"執行到 UDF (未定義) 指令", pc, cfsr::UndefInstr};
    case EmptyList: throw Fault{"暫存器清單為空", pc};
    case Undef32: throw Fault{"未定義的 32 位元指令 0x" + hex8(i.imm) + " (Cortex-M0 不支援 Thumb-2)", pc, cfsr::UndefInstr};
    default: throw Fault{"未定義的指令 0x" + hexN(i.imm, 4), pc, cfsr::UndefInstr};
    }
}

/// IT 區塊內的指令:條件不成立則略過;16 位元資料處理指令不更新旗標
int Cpu::execIt(const Insn& i, u32 pc) {
    const int c = int(it >> 4);
    itSaved = it;
    it = it & 7 ? (it & 0xE0) | (it << 1 & 0x1F) : 0;
    if (!cond(c)) return 1;
    const bool keep = (i.op >= LslI && i.op <= MovI) || (i.op >= And && i.op <= Mvn && i.op != Tst && i.op != Cmp && i.op != Cmn);
    if (!keep) return exec(i, pc);
    const u32 n = N, z = Z, cy = C, v = V;
    const int cyc = exec(i, pc);
    N = n; Z = z; C = cy; V = v;
    return cyc;
}
/// 空轉迴圈快轉:同一個向後跳躍點的暫存器完全相同,且期間沒有改變記憶體、沒有存取周邊,
/// 則在下一個事件之前必然重複同樣的動作,可直接前進整數圈。結果與逐道執行完全相同。
void Cpu::spinCheck(u32 pc) {
    if (dirty) { dirty = false; spin.pc = 1; return; }
    const u32 f = N << 3 | Z << 2 | C << 1 | V | Q << 4 | GE << 5;
    if (spin.pc == pc && spin.flags == f && !std::memcmp(spin.r, r, sizeof r)) {
        const u64 period = bus.cycles - spin.cyc;
        if (spinSkip && period && bus.limit > bus.cycles + period) {
            const u64 k = (bus.limit - bus.cycles - 1) / period;
            instrs += k * (instrs - spin.ins); bus.cycles += k * period;
        }
    } else { spin.pc = pc; spin.flags = f; std::memcpy(spin.r, r, sizeof r); }
    spin.cyc = bus.cycles; spin.ins = instrs;
}

int Cpu::step() {
    const u32 pc = r[15];
    itSaved = it;
    try {
        if (!T) throw Fault{"試圖以 ARM 狀態執行 (函式位址最低位元為 0)", pc, cfsr::InvState};
        const Insn i = bus.fetch(pc);
        npc = pc + i.len;
        int cyc = it ? execIt(i, pc) : exec(i, pc);
        if (core == Core::M7) cyc = (cyc + 1) / 2;
        r[15] = npc;
        instrs++;
        return cyc;
    } catch (const Fault& e) { return onFault(e, pc); }
}
int Cpu::onFault(const Fault& e, u32 pc) {
    lastFault = {e.reason, e.addr, pc, true};
    bus.limit = 0; dirty = true;
    if (v7) return takeFault(e, pc);
    if (execPrio(true) <= -1) { lockup = "HardFault/NMI 處理期間再次發生錯誤:" + e.reason; return 1; }
    bus.onHardFault(lastFault, exc::HardFault);
    return enterException(exc::HardFault, pc);
}
template <bool V7> void Cpu::loop() {
    try {
        do {
            const u32 pc = r[15];
            const Insn& i = bus.fetch(pc);
            npc = pc + i.len;
            int cyc;
            if constexpr (V7) {
                if (it) cyc = execIt(i, pc); else { itSaved = 0; cyc = exec(i, pc); }
                if (core == Core::M7) cyc = (cyc + 1) / 2;
            } else cyc = exec(i, pc);
            r[15] = npc;
            instrs++;
            bus.cycles += u64(cyc);
        } while (bus.cycles < bus.limit);
    } catch (const Fault& e) { bus.cycles += u64(onFault(e, r[15])); }
}
void Cpu::runFast() {
    if (!T) { bus.cycles += u64(step()); return; }          // T 只會因跳躍或例外改變,兩者都會離開迴圈
    if (v7) loop<true>(); else loop<false>();
}
