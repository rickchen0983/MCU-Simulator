// ARMv7E-M (Cortex-M4F / M7F) 專屬:32 位元 Thumb-2、DSP、單精度 FPU、可設定的錯誤例外。
// 編碼依據 ARMv7-M Architecture Reference Manual 第 A5、A6、A7 章。
#include "cpu.h"
#include "machine.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace {
enum W : u8 {
    WUndef, DpImm, DpReg, MovW, MovT, AddW, SubW, AdrW, Sat, Sat16, Sbfx, Ubfx, Bfi,
    Ld, St, Nop, Ldrd, Strd, Ldrex, Strex, Tb, LdmW, StmW,
    ShiftR, Extend, Par, QArith, RevB, Rev16W, Rbit, RevshW, Sel, Clz,
    Mla, Mls, SmlaXY, Smlad, SmlaW, Smlsd, Smmla, Usada, Mull, Div, SmlalXY, Smlald, Umaal,
    BcondW, BW, MsrW, MrsW, Clrex, Dsb, HintW, UdfW, Cop
};
enum F : u8 {
    FUndef, FDouble, FLdr, FStr, FLdm, FStm, FMov2, FMovCore, FMovLane, FVmrs, FVmsr,
    FMla, FMls, FNmla, FNmls, FMul, FNmul, FAdd, FSub, FDiv, FFma, FFms, FFnma, FFnms,
    FMovImm, FMov, FAbs, FNeg, FSqrt, FCvtB, FCmp, FCmpZ, FRint, FToInt, FFromInt, FToFix, FFromFix, FSel, FMaxnm, FMinnm
};
u32 ror(u32 v, u32 n) { return std::rotr(v, int(n & 31)); }
u32 sx(u32 v, int bits) { return u32(i32(v << (32 - bits)) >> (32 - bits)); }
Insn mk(u8 a, u32 d = 0, u32 n = 0, u32 m = 0, u32 imm = 0, u32 b = 0, u32 c = 0) { return {0, u8(d), u8(n), u8(m), imm, a, u8(b), u8(c), 4}; }
bool snan(u32 v) { return (v & 0x7F800000) == 0x7F800000 && (v & 0x7FFFFF) && !(v & 0x400000); }
bool nan(u32 v) { return (v & 0x7FFFFFFF) > 0x7F800000; }
float f32(u32 v) { return std::bit_cast<float>(v); }
u32 bits(float v) { return std::bit_cast<u32>(v); }
constexpr u32 QNan = 0x7FC00000;
}

// ================================================================ 解碼
Insn Cpu::decode32(u32 w) {
    const u32 h1 = w >> 16, n = h1 & 15, t = w >> 12 & 15, d = w >> 8 & 15, m = w & 15, imm8 = w & 0xFF;
    const u32 S = h1 >> 4 & 1;
    const Insn undef = mk(WUndef, 0, 0, 0, w);
    const u32 shN = (w >> 10 & 0x1C) | (w >> 6 & 3), shT = w >> 4 & 3;
    if ((h1 & 0xFE40) == 0xE800) {                                  // LDM / STM
        const u32 mode = h1 >> 7 & 3, list = w & 0xFFFF;
        if (mode == 0 || mode == 3 || n == 15 || std::popcount(list) < 2 || (list & 0x2000)) return undef;
        return mk(h1 & 16 ? LdmW : StmW, 0, n, 0, list, h1 >> 5 & 1, mode == 2);
    }
    if ((h1 & 0xFE40) == 0xE840) {                                  // LDRD / STRD / LDREX / TBB
        const u32 P = h1 >> 8 & 1, U = h1 >> 7 & 1, Wb = h1 >> 5 & 1;
        if (!P && !Wb) {
            if (!U) return S ? mk(Ldrex, t, n, 0, imm8 * 4, 2) : mk(Strex, d, n, t, imm8 * 4, 2);
            const u32 o = w >> 4 & 15;
            if (S && o < 2) return mk(Tb, 0, n, m, 0, o);
            if (o == 4 || o == 5) return S ? mk(Ldrex, t, n, 0, 0, o & 1) : mk(Strex, m, n, t, 0, o & 1);
            return undef;
        }
        return mk(S ? Ldrd : Strd, t, n, d, U ? imm8 * 4 : 0u - imm8 * 4, Wb, P ? 0 : 1);
    }
    if ((h1 & 0xFE00) == 0xEA00) {                                  // 資料處理(移位暫存器)
        const u32 op = h1 >> 5 & 15;
        if (op == 6) return S || (shT & 1) ? undef : mk(DpReg, d, n, m, shT && !shN ? 32 : shN, 6 << 1, shT);
        if (op == 5 || op == 7 || op == 9 || op == 12 || op == 15) return undef;
        u32 ty = shT, k = shN;
        if (!k && ty) { if (ty == 3) ty = 4; else k = 32; }         // ty 4 = RRX
        return mk(DpReg, d, n, m, k, op << 1 | S, ty);
    }
    if ((h1 & 0xEC00) == 0xEC00) return mk(Cop, 0, 0, 0, w);
    if ((h1 & 0xF800) == 0xF000 && !(w & 0x8000)) {
        const u32 i3 = (h1 >> 10 & 1) << 11 | (w >> 4 & 0x700), imm12 = i3 | imm8;
        if (!(h1 & 0x200)) {                                        // 可旋轉立即數
            u32 v, c = 2;
            switch (imm12 >> 8) {
            case 0: v = imm8; break;
            case 1: v = imm8 << 16 | imm8; break;
            case 2: v = imm8 << 24 | imm8 << 8; break;
            case 3: v = imm8 * 0x01010101u; break;
            default: v = ror(0x80 | (imm8 & 0x7F), imm12 >> 7); c = v >> 31;
            }
            const u32 op = h1 >> 5 & 15;
            if ((op >= 5 && op <= 7) || op == 9 || op == 12 || op == 15) return undef;
            return mk(DpImm, d, n, 0, v, op << 1 | S, c);
        }
        const u32 imm16 = n << 12 | imm12, lsb = (w >> 10 & 0x1C) | (w >> 6 & 3), wid = w & 31;
        switch (h1 >> 4 & 31) {
        case 0: return n == 15 ? mk(AdrW, d, 0, 0, imm12) : mk(AddW, d, n, 0, imm12);
        case 10: return n == 15 ? mk(AdrW, d, 0, 0, 0u - imm12) : mk(SubW, d, n, 0, imm12);
        case 4: return mk(MovW, d, 0, 0, imm16);
        case 12: return mk(MovT, d, 0, 0, imm16);
        case 16: case 24: return mk(Sat, d, n, 0, lsb, (h1 >> 7 & 1) << 1, wid);
        case 18: case 26: return lsb ? mk(Sat, d, n, 0, lsb, (h1 >> 7 & 1) << 1 | 1, wid) : mk(Sat16, d, n, 0, 0, (h1 >> 7 & 1) << 1, wid & 15);
        case 20: return mk(Sbfx, d, n, 0, lsb, 0, wid + 1);
        case 28: return mk(Ubfx, d, n, 0, lsb, 0, wid + 1);
        case 22: return wid < lsb ? undef : mk(Bfi, d, n, 0, lsb, 0, wid - lsb + 1);
        }
        return undef;
    }
    if ((h1 & 0xF800) == 0xF000) {                                  // 跳躍與雜項
        const u32 s = h1 >> 10 & 1, j1 = w >> 13 & 1, j2 = w >> 11 & 1, imm11 = w & 0x7FF;
        if (w & 0x1000) return mk(BW, 0, 0, 0, 4 + ((s ? 0xFF000000u : 0) | (~(j1 ^ s) & 1) << 23 | (~(j2 ^ s) & 1) << 22 | (h1 & 0x3FF) << 12 | imm11 << 1));
        if ((h1 >> 7 & 7) != 7) return mk(BcondW, h1 >> 6 & 15, 0, 0, 4 + ((s ? 0xFFF00000u : 0) | j2 << 19 | j1 << 18 | (h1 & 63) << 12 | imm11 << 1));
        if ((h1 & 0xFFE0) == 0xF380 && !(w & 0x1000) && (w & 0xF000) == 0x8000) return mk(MsrW, 0, n, 0, imm8, w >> 10 & 3);
        if ((h1 & 0xFFE0) == 0xF3E0) return mk(MrsW, d, 0, 0, imm8);
        if (h1 == 0xF3AF) return mk(HintW, 0, 0, 0, imm8);
        if (h1 == 0xF3BF) { const u32 o = w >> 4 & 15; if (o == 2) return mk(Clrex); if (o >= 4 && o <= 6) return mk(Dsb); }
        if ((h1 & 0xFFF0) == 0xF7F0 && (w & 0xF000) == 0xA000) return mk(UdfW);
        return undef;
    }
    if ((h1 & 0xFE00) == 0xF800) {                                  // 單一載入 / 儲存
        const u32 size = h1 >> 5 & 3, sgn = h1 >> 8 & 1;
        if (size == 3 || (sgn && (size == 2 || !S))) return undef;
        const u32 b = size | sgn << 2, op = S ? Ld : St, imm12 = w & 0xFFF;
        if (S && t == 15 && size != 2) return mk(Nop);              // PLD / PLI
        if (n == 15) return S ? mk(Ld, t, 15, 0, h1 & 0x80 ? imm12 : 0u - imm12, b, 3) : undef;
        if (h1 & 0x80) return mk(u8(op), t, n, 0, imm12, b, 0);
        if (!(w & 0xFC0)) return mk(u8(op), t, n, m, w >> 4 & 3, b, 4);
        if (!(w & 0x800)) return undef;
        const u32 P = w >> 10 & 1, U = w >> 9 & 1, Wb = w >> 8 & 1, off = U ? imm8 : 0u - imm8;
        if (!P && !Wb) return undef;
        return mk(u8(op), t, n, 0, off, b, !P ? 2 : Wb);
    }
    if ((h1 & 0xFF00) == 0xFA00) {                                  // 資料處理(暫存器)
        if ((w & 0xF000) != 0xF000) return undef;
        const u32 o1 = h1 >> 4 & 15, o2 = w >> 4 & 15;
        if (!o2 && o1 < 8) return mk(ShiftR, d, n, m, 0, o1 & 1, o1 >> 1);
        if (o1 < 6 && o2 >= 8) return mk(Extend, d, n, m, (o2 & 3) * 8, o1);
        if (o1 >= 8 && o2 < 8) { if ((o2 & 3) == 3 || (o1 & 7) == 3 || (o1 & 7) == 7) return undef; return mk(Par, d, n, m, 0, o1 & 7, o2); }
        if (o2 >= 8 && o2 < 12) switch (o1) {
        case 8: return mk(QArith, d, n, m, 0, o2 & 3);
        case 9: { static const u8 o[] = {RevB, Rev16W, Rbit, RevshW}; return mk(o[o2 & 3], d, 0, m); }
        case 10: if (o2 == 8) return mk(Sel, d, n, m); break;
        case 11: if (o2 == 8) return mk(Clz, d, 0, m); break;
        }
        return undef;
    }
    const u32 o1 = h1 >> 4 & 7, o2 = w >> 4 & 15;
    if ((h1 & 0xFF80) == 0xFB00) {                                  // 乘法
        if (o2 >= 4) return undef;
        switch (o1) {
        case 0: return o2 == 0 ? mk(Mla, d, n, m, 0, 0, t) : o2 == 1 ? mk(Mls, d, n, m, 0, 0, t) : undef;
        case 1: return mk(SmlaXY, d, n, m, 0, o2, t);
        case 2: return o2 < 2 ? mk(Smlad, d, n, m, 0, o2, t) : undef;
        case 3: return o2 < 2 ? mk(SmlaW, d, n, m, 0, o2, t) : undef;
        case 4: return o2 < 2 ? mk(Smlsd, d, n, m, 0, o2, t) : undef;
        case 5: return o2 < 2 ? mk(Smmla, d, n, m, 0, o2, t) : undef;
        case 6: return o2 < 2 ? mk(Smmla, d, n, m, 0, o2 | 2, t) : undef;
        default: return o2 == 0 ? mk(Usada, d, n, m, 0, 0, t) : undef;
        }
    }
    if ((h1 & 0xFF80) == 0xFB80) {                                  // 長乘法與除法;c = RdHi, d = RdLo
        if (o2 == 15 && (o1 == 1 || o1 == 3)) return mk(Div, d, n, m, 0, o1 == 3);
        if (o2 == 0 && !(o1 & 1)) return mk(Mull, t, n, m, 0, o1 >> 1, d);      // b:bit0 無號, bit1 累加
        if (o1 == 4 && o2 >= 8 && o2 < 12) return mk(SmlalXY, t, n, m, 0, o2 & 3, d);
        if ((o1 == 4 || o1 == 5) && (o2 & 14) == 12) return mk(Smlald, t, n, m, 0, (o2 & 1) | (o1 & 1) << 1, d);
        if (o1 == 6 && o2 == 6) return mk(Umaal, t, n, m, 0, 0, d);
    }
    return undef;
}

Insn Cpu::decodeFp(u32 w) {
    const u32 h1 = w >> 16, sz = w >> 8 & 1, rn = h1 & 15, rt = w >> 12 & 15;
    const u32 sd = rt << 1 | (h1 >> 6 & 1), sn = rn << 1 | (w >> 7 & 1), sm = (w & 15) << 1 | (w >> 5 & 1);
    const Insn undef = mk(FUndef, 0, 0, 0, w), dbl = mk(FDouble, 0, 0, 0, w);
    if (const u32 top = h1 >> 8; top != 0xEC && top != 0xED && top != 0xEE && top != 0xFE) return undef;
    if ((h1 & 0xFE00) == 0xEC00) {
        const u32 P = h1 >> 8 & 1, U = h1 >> 7 & 1, D = h1 >> 6 & 1, Wb = h1 >> 5 & 1, L = h1 >> 4 & 1, imm = (w & 0xFF) * 4;
        const u32 fd = sz ? (D << 4 | rt) * 2 : sd;
        if (!P && !U && !Wb) {
            if (!D) return undef;
            return (w & 0xD0) == 0x10 ? mk(FMov2, rt, rn, sz ? ((w >> 5 & 1) << 4 | (w & 15)) * 2 : sm, 0, L) : undef;
        }
        if (P && !Wb) return mk(L ? FLdr : FStr, fd, rn, 0, U ? imm : 0u - imm, sz);
        if (P == U) return undef;
        const u32 cnt = sz ? (w & 0xFE) : (w & 0xFF);
        if (!cnt || fd + cnt > 32) return undef;
        return mk(L ? FLdm : FStm, fd, rn, 0, cnt, Wb, P);          // c=1:先遞減 (DB);位移量為 imm8*4
    }
    if ((h1 & 0xFF00) == 0xFE00) {                                  // FPv5
        if (w & 0x10) return undef;
        if (sz) return dbl;
        if (!(h1 & 0x80)) return mk(FSel, sd, sn, sm, 0, h1 >> 4 & 3);
        if ((h1 & 0xB0) == 0x80) return mk(w & 0x40 ? FMinnm : FMaxnm, sd, sn, sm);
        if ((h1 & 0xBC) == 0xB8 && (w & 0xC0) == 0x40) return mk(FRint, sd, 0, sm, 0, 4 + (h1 & 3));
        if ((h1 & 0xBC) == 0xBC && (w & 0x40)) return mk(FToInt, sd, 0, sm, 0, 4 + (h1 & 3), w >> 7 & 1);
        return undef;
    }
    if (w & 0x10) {                                                 // 核心暫存器 <-> FPU
        const u32 o = h1 >> 5 & 7, L = h1 >> 4 & 1;
        if (sz) return !(o & 4) && !(w & 0x60) ? mk(FMovLane, ((w >> 7 & 1) << 4 | rn) * 2 + (o & 1), 0, rt, 0, L) : undef;
        if (o == 0) return mk(FMovCore, sn, 0, rt, 0, L);
        if (o == 7) return mk(L ? FVmrs : FVmsr, rt, rn);
        return undef;
    }
    const u32 o1 = h1 >> 4 & 15, o2 = h1 & 15, hi = w >> 6 & 1;
    if (sz && !((o1 & 11) == 11 && hi && (o2 & 14) == 2)) return dbl;
    switch (o1 & 11) {
    case 0: return mk(hi ? FMls : FMla, sd, sn, sm);
    case 1: return mk(hi ? FNmla : FNmls, sd, sn, sm);
    case 2: return mk(hi ? FNmul : FMul, sd, sn, sm);
    case 3: return mk(hi ? FSub : FAdd, sd, sn, sm);
    case 8: return hi ? undef : mk(FDiv, sd, sn, sm);
    case 9: return mk(hi ? FFnma : FFnms, sd, sn, sm);
    case 10: return mk(hi ? FFms : FFma, sd, sn, sm);
    }
    if (!hi) {
        const u32 v = o2 << 4 | (w & 15);
        return mk(FMovImm, sd, 0, 0, (v & 0x80) << 24 | (v & 0x40 ? 0x3E000000u : 0x40000000u) | (v & 0x3F) << 19);
    }
    const u32 top = w >> 7 & 1;
    switch (o2) {
    case 0: return mk(top ? FAbs : FMov, sd, 0, sm);
    case 1: return mk(top ? FSqrt : FNeg, sd, 0, sm);
    case 2: case 3: return sz ? dbl : mk(FCvtB, sd, 0, sm, 0, top, o2 & 1);
    case 4: return mk(FCmp, sd, 0, sm, 0, top);
    case 5: return mk(FCmpZ, sd, 0, 0, 0, top);
    case 6: return mk(FRint, sd, 0, sm, 0, top ? 3 : 8);            // 捨入模式:0~3 同 FPSCR,4~7 = A N P M,8 = 依 FPSCR
    case 7: return top ? dbl : mk(FRint, sd, 0, sm, 0, 8);
    case 8: return mk(FFromInt, sd, 0, sm, 0, top);
    case 12: case 13: return mk(FToInt, sd, 0, sm, 0, top ? 3 : 8, o2 & 1);
    default: {
        const u32 size = top ? 32 : 16, frac = size - ((w & 15) << 1 | (w >> 5 & 1));
        return frac > size ? undef : mk(o2 & 4 ? FToFix : FFromFix, sd, 0, 0, frac, size, !(o2 & 1));
    }
    }
}

// ================================================================ 整數指令
u32 Cpu::alu(u32 op, bool S, u32 x, u32 y, u32 cy) {
    u32 v;
    switch (op) {
    case 0: v = x & y; break;
    case 1: v = x & ~y; break;
    case 2: v = x | y; break;
    case 3: v = x | ~y; break;
    case 4: v = x ^ y; break;
    case 8: if (S) return add(x, y, 0); return x + y;
    case 10: if (S) return add(x, y, C); return x + y + C;
    case 11: if (S) return add(x, ~y, C); return x - y - 1 + C;
    case 13: if (S) return add(x, ~y, 1); return x - y;
    default: if (S) return add(y, ~x, 1); return y - x;             // RSB
    }
    if (S) { nz(v); if (cy < 2) C = cy; }
    return v;
}
void Cpu::writeMsr(u32 k, u32 mask, u32 v) {
    if (k <= 3) { if (mask & 2) { setFlags(v); Q = v >> 27 & 1; } if (mask & 1) GE = v >> 16 & 15; return; }
    if (k == 20) {
        if (privileged()) { npriv = v & 1; if (!ipsr) setSpsel(v >> 1 & 1); }
        fpca = v >> 2 & 1; attention();
        return;
    }
    if (!privileged()) return;
    switch (k) {
    case 8: (spsel ? otherSp : r[13]) = v & ~3u; break;
    case 9: (spsel ? r[13] : otherSp) = v & ~3u; break;
    case 16: primask = v & 1; break;
    case 17: basepri = v & prioMask; break;
    case 18: v &= prioMask; if (v && (!basepri || v < basepri)) basepri = v; break;
    case 19: if (!(v & 1) || execPrio(false) > -1) faultmask = v & 1; break;
    default: return;
    }
    attention();
}
u32 Cpu::readMrs(u32 k) const {
    if (k <= 7) return (k & 1 ? u32(ipsr) : 0) | (k & 4 ? 0 : xpsr() & 0xF80F0000);
    if (k == 20) return npriv | spsel << 1 | fpca << 2;
    if (!privileged()) return 0;
    return k == 8 ? msp() : k == 9 ? psp() : k == 16 ? primask : k == 17 || k == 18 ? basepri : k == 19 ? faultmask : 0;
}

int Cpu::exec32(const Insn& i, u32 pc) {
    const u32 a = r[i.n], b = r[i.m];
    u32& d = r[i.d];
    auto lo = [](u32 v) { return i32(int16_t(v)); };
    auto hi = [](u32 v) { return i32(v) >> 16; };
    auto accQ = [&](i64 v) { if (v != i32(v)) Q = 1; return u32(v); };
    auto satS = [&](i64 v, int n) { const i64 mx = (i64(1) << (n - 1)) - 1, mn = -mx - 1; if (v > mx) { Q = 1; return u32(mx); } if (v < mn) { Q = 1; return u32(mn); } return u32(v); };
    auto satU = [&](i64 v, int n) { const i64 mx = (i64(1) << n) - 1; if (v > mx) { Q = 1; return u32(mx); } if (v < 0) { Q = 1; return 0u; } return u32(v); };
    auto align4 = [&](u32 p, const char* what) { if (p & 3) throw Fault{std::string(what) + " 的位址 0x" + hex8(p) + " 未對齊", p, cfsr::Unaligned}; };
    auto jump = [&](u32 v) { const int extra = branchX(v); if (!extra && !tailChain) popCall(npc, r[13]); return extra; };

    switch (i.a) {
    case DpImm: case DpReg: {
        u32 y, cy; const u32 op = i.b >> 1; const bool S = i.b & 1;
        if (i.a == DpImm) { y = i.imm; cy = i.c; }
        else {
            const u32 k = i.imm; y = b; cy = 2;
            switch (i.c) {
            case 0: if (k) { cy = b >> (32 - k) & 1; y = b << k; } break;
            case 1: cy = b >> (k - 1) & 1; y = k == 32 ? 0 : b >> k; break;
            case 2: if (k) { cy = b >> (k - 1) & 1; y = u32(i32(b) >> std::min(k, 31u)); } break;
            case 3: cy = b >> (k - 1) & 1; y = ror(b, k); break;
            case 4: cy = b & 1; y = C << 31 | b >> 1; break;
            }
            if (op == 6) { d = i.c ? (a & 0xFFFF0000) | (y & 0xFFFF) : (a & 0xFFFF) | (y & 0xFFFF0000); return 1; }   // PKHBT / PKHTB
        }
        if (i.d == 15) {                                            // TST / TEQ / CMN / CMP
            if (!S) throw Fault{"未定義的資料處理指令", pc, cfsr::UndefInstr};
            alu(op, true, a, y, cy); return 1;
        }
        const u32 v = i.n == 15 ? (op == 2 ? alu(2, S, 0, y, cy) : alu(3, S, 0, y, cy)) : alu(op, S, a, y, cy);
        d = i.d == 13 ? v & ~3u : v;
        return 1;
    }
    case MovW: d = i.imm; return 1;
    case MovT: d = (d & 0xFFFF) | i.imm << 16; return 1;
    case AddW: d = a + i.imm; if (i.d == 13) d &= ~3u; return 1;
    case SubW: d = a - i.imm; if (i.d == 13) d &= ~3u; return 1;
    case AdrW: d = ((pc + 4) & ~3u) + i.imm; return 1;
    case Sat: {
        const i32 v = i.b & 1 ? i32(a) >> i.imm : i32(a << i.imm);
        d = i.b & 2 ? satU(v, i.c) : satS(v, i.c + 1);
        return 1;
    }
    case Sat16: {
        const u32 l = i.b ? satU(lo(a), i.c) : satS(lo(a), i.c + 1), h = i.b ? satU(hi(a), i.c) : satS(hi(a), i.c + 1);
        d = (l & 0xFFFF) | h << 16; return 1;
    }
    case Sbfx: d = u32(i32(a << (32 - i.imm - i.c)) >> (32 - i.c)); return 1;
    case Ubfx: d = a << (32 - i.imm - i.c) >> (32 - i.c); return 1;
    case Bfi: { const u32 mask = (i.c == 32 ? ~0u : (1u << i.c) - 1) << i.imm; d = (d & ~mask) | (i.n == 15 ? 0 : a << i.imm & mask); return 1; }

    case Ld: case St: {
        u32 p;
        switch (i.c) {
        case 0: case 1: p = a + i.imm; break;
        case 2: p = a; break;
        case 3: p = ((pc + 4) & ~3u) + i.imm; break;
        default: p = a + (b << i.imm);
        }
        const int size = 1 << (i.b & 3);
        if (i.a == St) {
            bus.write(p, size, size == 4 ? d : d & ((1u << size * 8) - 1));
            if (i.c == 1 || i.c == 2) r[i.n] = a + i.imm;
            return 2;
        }
        u32 v = bus.read(p, size);
        if (i.b & 4) v = sx(v, size * 8);
        if (i.c == 1 || i.c == 2) r[i.n] = a + i.imm;
        if (i.d == 15) return 4 + jump(v);
        d = v;
        return 2;
    }
    case Nop: return 1;
    case Ldrd: {
        const u32 base = i.n == 15 ? (pc + 4) & ~3u : a, p = i.c ? base : base + i.imm;
        align4(p, "LDRD");
        const u32 x = bus.read(p, 4), y = bus.read(p + 4, 4);
        if (i.b) r[i.n] = a + i.imm;
        d = x; r[i.m] = y;
        return 3;
    }
    case Strd: {
        const u32 p = i.c ? a : a + i.imm;
        align4(p, "STRD");
        bus.write(p, 4, d); bus.write(p + 4, 4, b);
        if (i.b) r[i.n] = a + i.imm;
        return 3;
    }
    case Ldrex: {
        const u32 p = a + i.imm; const int size = 1 << i.b;
        if (p & u32(size - 1)) throw Fault{"LDREX 的位址 0x" + hex8(p) + " 未對齊", p, cfsr::Unaligned};
        d = bus.read(p, size); exAddr = p; exOn = true; dirty = true;
        return 2;
    }
    case Strex: {
        const u32 p = a + i.imm; const int size = 1 << i.b;
        if (p & u32(size - 1)) throw Fault{"STREX 的位址 0x" + hex8(p) + " 未對齊", p, cfsr::Unaligned};
        if (exOn && exAddr == p) { bus.write(p, size, size == 4 ? b : b & ((1u << size * 8) - 1)); d = 0; } else d = 1;
        exOn = false; dirty = true;
        return 2;
    }
    case Tb: {
        const u32 base = i.n == 15 ? pc + 4 : a, v = i.b ? bus.read(base + b * 2, 2) : bus.read(base + b, 1);
        npc = pc + 4 + v * 2;
        return 4;
    }
    case LdmW: {
        const u32 cnt = u32(std::popcount(i.imm)), base = i.c ? a - cnt * 4 : a;
        align4(base, "LDM");
        u32 v[16], p = base;
        for (u32 k = 0; k < cnt; k++, p += 4) v[k] = bus.read(p, 4);
        if (i.b) r[i.n] = i.c ? base : p;
        u32 c = 0;
        for (u32 k = 0; k < 15; k++) if (i.imm >> k & 1) r[k] = v[c++];
        return i.imm & 0x8000 ? int(3 + cnt) + jump(v[c]) : int(1 + cnt);
    }
    case StmW: {
        const u32 cnt = u32(std::popcount(i.imm)), base = i.c ? a - cnt * 4 : a;
        align4(base, "STM");
        u32 p = base;
        for (u32 k = 0; k < 15; k++) if (i.imm >> k & 1) { bus.write(p, 4, r[k]); p += 4; }
        if (i.b) r[i.n] = i.c ? base : p;
        return int(1 + cnt);
    }

    case ShiftR: {
        const u32 k = b & 0xFF, c0 = C; u32 v = a;
        switch (i.c) {
        case 0: v = lsl(a, k); break;
        case 1: v = lsr(a, k); break;
        case 2: v = asr(a, k); break;
        default: if (k) { v = ror(a, k); C = v >> 31; }
        }
        if (i.b) nz(v); else C = c0;
        d = v;
        return 1;
    }
    case Extend: {
        const u32 x = ror(b, i.imm), base = i.n == 15 ? 0 : a;
        switch (i.b) {
        case 0: d = base + sx(x, 16); break;
        case 1: d = base + (x & 0xFFFF); break;
        case 2: d = ((base + sx(x, 8)) & 0xFFFF) | (((base >> 16) + sx(x >> 16, 8)) & 0xFFFF) << 16; break;
        case 3: d = ((base + (x & 0xFF)) & 0xFFFF) | (((base >> 16) + (x >> 16 & 0xFF)) & 0xFFFF) << 16; break;
        case 4: d = base + sx(x, 8); break;
        default: d = base + (x & 0xFF);
        }
        return 1;
    }
    case Par: {                                                     // 平行加減:b = 運算, c = 前綴
        const bool uns = i.c & 4; const u32 pre = i.c & 3;           // 0 一般(設 GE)、1 飽和、2 減半
        u32 res = 0, ge = 0;
        auto lane = [&](i32 x, i32 y, bool minus, int sh, int width, u32 geBits) {
            i32 v = minus ? x - y : x + y;
            if (pre == 0) { if (uns ? (minus ? v >= 0 : v >= (1 << width)) : v >= 0) ge |= geBits; }
            else if (pre == 1) v = uns ? std::clamp(v, 0, (1 << width) - 1) : std::clamp(v, -(1 << (width - 1)), (1 << (width - 1)) - 1);
            else v >>= 1;
            res |= (u32(v) & ((1u << width) - 1)) << sh;
        };
        auto part = [&](u32 v, int sh, int width) { const u32 x = v >> sh & ((1u << width) - 1); return uns ? i32(x) : i32(sx(x, width)); };
        if (i.b == 0 || i.b == 4) for (int k = 0; k < 4; k++) lane(part(a, k * 8, 8), part(b, k * 8, 8), i.b == 4, k * 8, 8, 1u << k);
        else {
            const bool x = i.b == 2 || i.b == 6;                    // ASX / SAX:交換半字組
            lane(part(a, 0, 16), part(b, x ? 16 : 0, 16), i.b == 5 || i.b == 2, 0, 16, 3);
            lane(part(a, 16, 16), part(b, x ? 0 : 16, 16), i.b == 5 || i.b == 6, 16, 16, 12);
        }
        if (pre == 0) GE = ge;
        d = res;
        return 1;
    }
    case QArith: {
        const i64 x = i32(b); i64 y = i32(a);
        if (i.b & 1) y = i32(satS(y * 2, 32));
        d = satS(i.b & 2 ? x - y : x + y, 32);
        return 1;
    }
    case RevB: d = b >> 24 | (b >> 8 & 0xFF00) | (b << 8 & 0xFF0000) | b << 24; return 1;
    case Rev16W: d = (b >> 8 & 0x00FF00FF) | (b << 8 & 0xFF00FF00); return 1;
    case RevshW: d = sx((b << 8 & 0xFF00) | (b >> 8 & 0xFF), 16); return 1;
    case Rbit: { u32 v = b; v = (v >> 1 & 0x55555555) | (v & 0x55555555) << 1; v = (v >> 2 & 0x33333333) | (v & 0x33333333) << 2; v = (v >> 4 & 0x0F0F0F0F) | (v & 0x0F0F0F0F) << 4; d = v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24; return 1; }
    case Sel: { u32 m = 0; for (int k = 0; k < 4; k++) if (GE >> k & 1) m |= 0xFFu << k * 8; d = (a & m) | (b & ~m); return 1; }
    case Clz: d = u32(std::countl_zero(b)); return 1;

    case Mla: d = a * b + (i.c == 15 ? 0 : r[i.c]); return i.c == 15 ? 1 : 2;
    case Mls: d = r[i.c] - a * b; return 2;
    case SmlaXY: { const i32 p = (i.b & 2 ? hi(a) : lo(a)) * (i.b & 1 ? hi(b) : lo(b)); d = i.c == 15 ? u32(p) : accQ(i64(p) + i32(r[i.c])); return 1; }
    case Smlad: { const u32 y = i.b ? ror(b, 16) : b; d = accQ(i64(lo(a)) * lo(y) + i64(hi(a)) * hi(y) + (i.c == 15 ? 0 : i32(r[i.c]))); return 1; }
    case Smlsd: { const u32 y = i.b ? ror(b, 16) : b; d = accQ(i64(lo(a)) * lo(y) - i64(hi(a)) * hi(y) + (i.c == 15 ? 0 : i32(r[i.c]))); return 1; }
    case SmlaW: { const i64 p = i64(i32(a)) * (i.b ? hi(b) : lo(b)) >> 16; d = i.c == 15 ? u32(p) : accQ(p + i32(r[i.c])); return 1; }
    case Smmla: {
        const u64 p = u64(i64(i32(a)) * i32(b)), acc = i.c == 15 ? 0 : u64(r[i.c]) << 32, rnd = i.b & 1 ? 0x80000000u : 0;
        d = u32((i.b & 2 ? acc - p + rnd : acc + p + rnd) >> 32);
        return 1;
    }
    case Usada: { u32 v = i.c == 15 ? 0 : r[i.c]; for (int k = 0; k < 32; k += 8) v += u32(std::abs(i32(a >> k & 255) - i32(b >> k & 255))); d = v; return 1; }
    case Mull: {
        u64 v = i.b & 1 ? u64(a) * b : u64(i64(i32(a)) * i32(b));
        if (i.b & 2) v += u64(r[i.c]) << 32 | d;
        d = u32(v); r[i.c] = u32(v >> 32);
        return 1;
    }
    case SmlalXY: { const u64 v = (u64(r[i.c]) << 32 | d) + u64(i64((i.b & 2 ? hi(a) : lo(a)) * (i.b & 1 ? hi(b) : lo(b)))); d = u32(v); r[i.c] = u32(v >> 32); return 1; }
    case Smlald: {
        const u32 y = i.b & 1 ? ror(b, 16) : b; const i64 p = i64(lo(a)) * lo(y), q = i64(hi(a)) * hi(y);
        const u64 v = (u64(r[i.c]) << 32 | d) + u64(i.b & 2 ? p - q : p + q);
        d = u32(v); r[i.c] = u32(v >> 32);
        return 1;
    }
    case Umaal: { const u64 v = u64(a) * b + d + r[i.c]; d = u32(v); r[i.c] = u32(v >> 32); return 1; }
    case Div: {
        if (!b) { if (ccr & 16) throw Fault{"除以零", pc, cfsr::DivByZero}; d = 0; return 2; }
        const int cyc = 2 + std::max(0, std::countl_zero(b) - std::countl_zero(a)) / 3;
        d = i.b ? a / b : a == 0x80000000 && b == ~0u ? a : u32(i32(a) / i32(b));
        return cyc;
    }

    case BcondW: if (!cond(i.d)) return 1; npc = pc + i.imm; if (i.imm >> 31) spinCheck(pc); return 3;
    case BW: npc = pc + i.imm; if (i.imm >> 31) spinCheck(pc); return 3;
    case MsrW: writeMsr(i.imm, i.b, a); return 2;
    case MrsW: d = readMrs(i.imm); return 2;
    case Clrex: exOn = false; return 1;
    case Dsb: return 1;
    case HintW:
        if (i.imm == 2) { if (event) event = false; else { sleeping = Wfe; attention(); } }
        else if (i.imm == 3) { sleeping = Wfi; attention(); }
        else if (i.imm == 4) event = true;
        return 1;
    case UdfW: throw Fault{"執行到 UDF.W (未定義) 指令", pc, cfsr::UndefInstr};
    case Cop: throw Fault{"不存在的協同處理器指令 0x" + hex8(i.imm), pc, cfsr::NoCp};
    default: throw Fault{"未定義的 32 位元指令 0x" + hex8(i.imm), pc, cfsr::UndefInstr};
    }
}

// ================================================================ FPU
u32 Cpu::fpIn(u32 a) const { return (fpscr >> 24 & 1) && !(a & 0x7F800000) ? a & 0x80000000 : a; }        // FZ
u32 Cpu::fpNan(u32 a, u32 b) {
    if (snan(a) || snan(b) || (!nan(a) && !nan(b))) fpscr |= 1;                                           // IOC
    if (fpscr >> 25 & 1) return QNan;
    return (snan(a) ? a : snan(b) ? b : nan(a) ? a : nan(b) ? b : QNan) | 0x400000;
}
u32 Cpu::fpOut(float v, u32 a, u32 b) {
    if (std::isnan(v)) return fpNan(a, b);
    u32 x = bits(v);
    if ((x & 0x7FFFFFFF) == 0x7F800000 && (a & 0x7F800000) != 0x7F800000 && (b & 0x7F800000) != 0x7F800000) fpscr |= 4;   // OFC
    if ((fpscr >> 24 & 1) && !(x & 0x7F800000) && (x & 0x7FFFFF)) { x &= 0x80000000; fpscr |= 8; }
    return x;
}
/// a*b+c,只捨入一次。乘積在 double 中是精確的;加法以「捨入至奇數」避免二次捨入
u32 Cpu::fpFma(u32 a, u32 b, u32 c) {
    a = fpIn(a); b = fpIn(b); c = fpIn(c);
    const double p = double(f32(a)) * f32(b), z = f32(c);
    if (nan(a) || nan(b) || nan(c) || std::isnan(p)) {
        if (snan(c)) return fpNan(c, a);
        if (nan(c) && !snan(a) && !snan(b)) { if (std::isnan(p) && !nan(a) && !nan(b)) return fpNan(0, 0); return fpNan(c, c); }
        return fpNan(a, b);
    }
    double s = p + z;
    if (std::isnan(s)) return fpNan(0, 0);
    if (std::isfinite(s)) {
        const double bb = s - p, err = (p - (s - bb)) + (z - bb);
        if (err != 0 && !(std::bit_cast<u64>(s) & 1)) s = std::nextafter(s, (err > 0) ? INFINITY : -INFINITY);
    }
    return fpOut(float(s), a, b);
}
void Cpu::fpCmp(u32 a, u32 b) {
    const float x = f32(fpIn(a)), y = f32(fpIn(b));
    const u32 f = std::isnan(x) || std::isnan(y) ? 3 : x == y ? 6 : x < y ? 8 : 2;
    fpscr = (fpscr & 0x0FFFFFFF) | f << 28;
}
double Cpu::fpRound(double v, int mode) const {
    if (mode == 8) mode = int(fpscr >> 22 & 3);
    switch (mode) {
    case 4: return std::round(v);                                   // A:遠離零
    case 1: case 6: return std::ceil(v);
    case 2: case 7: return std::floor(v);
    case 3: return std::trunc(v);
    default: { const double f = std::floor(v), df = v - f; const double x = df > 0.5 || (df == 0.5 && std::fmod(f, 2) != 0) ? f + 1 : f; return x == 0 ? std::copysign(0.0, v) : x; }
    }
}
u32 Cpu::fpToInt(double v, int mode, bool sgn, int n) {
    if (std::isnan(v)) { fpscr |= 1; return 0; }
    const double x = fpRound(v, mode), mx = std::ldexp(1.0, sgn ? n - 1 : n) - 1, mn = sgn ? -std::ldexp(1.0, n - 1) : 0;
    if (x > mx) { fpscr |= 1; return u32(i64(mx)); }
    if (x < mn) { fpscr |= 1; return u32(i64(mn)); }
    return u32(i64(x));
}

int Cpu::execFp(const Insn& i, u32 pc) {
    if ((cpacr >> 20 & 15) != 15) throw Fault{"使用 FPU 指令,但 CPACR 尚未啟用 FPU(SystemInit 未執行 SCB->CPACR 設定?)", pc, cfsr::NoCp};
    if (!fpca) { fpca = 1; fpscr = (fpscr & ~0x07C00000u) | (fpdscr & 0x07C00000); }
    dirty = true;                                                   // 空轉判斷不比對 FPU 暫存器
    u32& d = s[i.d & 31];
    const u32 a = s[i.n & 31], b = s[i.m & 31];
    auto bin = [&](u32 x, u32 y, auto f) { x = fpIn(x); y = fpIn(y); return fpOut(f(f32(x), f32(y)), x, y); };
    auto mul = [&](u32 x, u32 y) { return bin(x, y, [](float p, float q) { return p * q; }); };
    auto sum = [&](u32 x, u32 y) { return bin(x, y, [](float p, float q) { return p + q; }); };
    auto neg = [](u32 x) { return x ^ 0x80000000; };
    switch (i.a) {
    case FLdr: case FStr: {
        const u32 p = (i.n == 15 ? (pc + 4) & ~3u : r[i.n]) + i.imm;
        if (p & 3) throw Fault{"VLDR/VSTR 的位址 0x" + hex8(p) + " 未對齊", p, cfsr::Unaligned};
        for (u32 k = 0; k <= i.b; k++) { if (i.a == FLdr) s[i.d + k] = bus.read(p + k * 4, 4); else bus.write(p + k * 4, 4, s[i.d + k]); }
        return 2 + i.b;
    }
    case FLdm: case FStm: {
        const u32 cnt = i.imm, base = r[i.n], p = i.c ? base - cnt * 4 : base;
        if (p & 3) throw Fault{"VLDM/VSTM 的位址 0x" + hex8(p) + " 未對齊", p, cfsr::Unaligned};
        for (u32 k = 0; k < cnt; k++) { if (i.a == FLdm) s[i.d + k] = bus.read(p + k * 4, 4); else bus.write(p + k * 4, 4, s[i.d + k]); }
        if (i.b) r[i.n] = i.c ? p : base + cnt * 4;
        return int(1 + cnt);
    }
    case FMov2: if (i.b) { const u32 x = s[i.m], y = s[(i.m + 1) & 31]; r[i.d] = x; r[i.n] = y; } else { s[i.m] = r[i.d]; s[(i.m + 1) & 31] = r[i.n]; } return 2;
    case FMovCore: case FMovLane: if (i.b) r[i.m] = d; else d = r[i.m]; return 1;
    case FVmrs:
        if (i.n == 1) { if (i.d == 15) setFlags(fpscr); else r[i.d] = fpscr; }
        else r[i.d] = i.n == 0 ? (core == Core::M7 ? 0x41110270u : 0x41033000u) : i.n == 7 ? 0x10110021 : i.n == 6 ? 0x11000011 : 0;
        return 1;
    case FVmsr:
        if (i.n == 1) {
            fpscr = r[i.d] & 0xF7C0009F;
            if (fpscr >> 22 & 3) bus.log("rmode", "FPSCR 設定了非預設的捨入模式:加減乘除仍以「捨入至最近」計算,只有轉整數會依設定捨入");
        }
        return 1;
    case FMla: d = sum(d, mul(a, b)); return 3;
    case FMls: d = sum(d, neg(mul(a, b))); return 3;
    case FNmla: d = sum(neg(d), neg(mul(a, b))); return 3;
    case FNmls: d = sum(neg(d), mul(a, b)); return 3;
    case FMul: d = mul(a, b); return 1;
    case FNmul: d = neg(mul(a, b)); return 1;
    case FAdd: d = sum(a, b); return 1;
    case FSub: d = bin(a, b, [](float p, float q) { return p - q; }); return 1;
    case FDiv: if (!(fpIn(b) & 0x7FFFFFFF) && (a & 0x7FFFFFFF) && (a & 0x7F800000) != 0x7F800000) fpscr |= 2;
        d = bin(a, b, [](float p, float q) { return p / q; }); return 14;
    case FFma: d = fpFma(a, b, d); return 3;
    case FFms: d = fpFma(neg(a), b, d); return 3;
    case FFnma: d = fpFma(neg(a), b, neg(d)); return 3;
    case FFnms: d = fpFma(a, b, neg(d)); return 3;
    case FMovImm: d = i.imm; return 1;
    case FMov: d = b; return 1;
    case FAbs: d = b & 0x7FFFFFFF; return 1;
    case FNeg: d = neg(b); return 1;
    case FSqrt: { const u32 x = fpIn(b); d = nan(x) ? fpNan(x, x) : (x >> 31) && (x & 0x7FFFFFFF) ? fpNan(0, 0) : bits(std::sqrt(f32(x))); return 14; }
    case FCvtB: {
        const u32 sh = i.b * 16; const bool ahp = fpscr >> 26 & 1;
        if (!i.c) {                                                 // 半精度 → 單精度
            const u32 h = b >> sh & 0xFFFF, sg = (h & 0x8000) << 16, e = h >> 10 & 31, f = h & 1023;
            if (e == 31 && !ahp) d = f ? ((fpscr >> 25 & 1) ? QNan : sg | 0x7FC00000 | f << 13) : sg | 0x7F800000;
            else d = sg | bits(e ? std::ldexp(float(1024 + f), int(e) - 25) : std::ldexp(float(f), -24));
        } else {                                                    // 單精度 → 半精度
            const u32 sg = b >> 16 & 0x8000; const float v = std::fabs(f32(b)); u32 h;
            if (nan(b)) { if (snan(b) || ahp) fpscr |= 1; h = ahp ? sg : (fpscr >> 25 & 1) ? 0x7E00 : sg | 0x7E00 | (b >> 13 & 0x1FF); }
            else if (std::isinf(v)) { h = sg | (ahp ? 0x7FFF : 0x7C00); if (ahp) fpscr |= 1; }
            else if (v < std::ldexp(1.0f, -14)) h = sg | u32(fpRound(std::ldexp(double(v), 24), 5));
            else { int e; std::frexp(v, &e); u32 f = u32(fpRound(std::ldexp(double(v), 11 - e), 5)); if (f == 2048) { f = 1024; e++; } const int be = e + 14; h = be >= (ahp ? 32 : 31) ? (fpscr |= 4, sg | (ahp ? 0x7FFF : 0x7C00)) : sg | u32(be) << 10 | (f & 1023); }
            d = (d & ~(0xFFFFu << sh)) | h << sh;
        }
        return 1;
    }
    case FCmp: case FCmpZ: { const u32 y = i.a == FCmp ? b : 0; if (snan(d) || snan(y) || (i.b && (nan(d) || nan(y)))) fpscr |= 1; fpCmp(d, y); return 1; }
    case FRint: { const u32 x = fpIn(b); d = nan(x) ? fpNan(x, x) : (x & 0x7F800000) == 0x7F800000 ? x : (bits(float(fpRound(f32(x), i.b))) & 0x7FFFFFFF) | (x & 0x80000000); return 1; }
    case FToInt: d = fpToInt(f32(fpIn(b)), i.b, i.c, 32); return 1;
    case FFromInt: d = bits(i.b ? float(i32(b)) : float(b)); return 1;
    case FToFix: { const u32 v = fpToInt(std::ldexp(double(f32(fpIn(d))), int(i.imm)), 3, i.c, i.b); d = i.b == 16 ? (i.c ? sx(v, 16) : v & 0xFFFF) : v; return 1; }
    case FFromFix: { const double v = i.b == 16 ? (i.c ? double(int16_t(d)) : double(d & 0xFFFF)) : (i.c ? double(i32(d)) : double(d)); d = bits(float(std::ldexp(v, -int(i.imm)))); return 1; }
    case FSel: if (core != Core::M7) break; { static const int c[] = {0, 6, 10, 12}; d = cond(c[i.b]) ? a : b; } return 1;
    case FMaxnm: case FMinnm: {
        if (core != Core::M7) break;
        const u32 x = fpIn(a), y = fpIn(b);
        if (snan(x) || snan(y) || (nan(x) && nan(y))) d = fpNan(x, y);
        else if (nan(x)) d = y; else if (nan(y)) d = x;
        else { const bool lt = f32(x) < f32(y) || (f32(x) == f32(y) && (x >> 31)); d = lt == (i.a == FMaxnm) ? y : x; }
        return 1;
    }
    case FDouble: throw Fault{"雙精度 FPU 指令 0x" + hex8(i.imm) + ",但這顆晶片只有單精度 FPU(請檢查 -mfpu 設定)", pc, cfsr::UndefInstr};
    }
    throw Fault{"未定義的 FPU 指令 0x" + hex8(i.imm), pc, cfsr::UndefInstr};
}

// ================================================================ 錯誤例外
int Cpu::takeFault(const Fault& e, u32 pc) {
    it = itSaved;
    int n = exc::HardFault;
    if (e.cfsr != 1u << 31) {                                       // 1<<31:直接升級(SVC 優先權不足)
        const u32 bits = e.cfsr ? e.cfsr : cfsr::PrecisErr | cfsr::BfarValid;
        cfsrReg |= bits;
        if (bits & cfsr::BfarValid) bfar = e.addr;
        n = bits & 0xFFFF0000 ? exc::UsageFault : bits & 0xFF00 ? exc::BusFault : exc::MemManage;
    }
    const int cur = execPrio(false);
    if (n != exc::HardFault && (!enable[n] || group(n) >= cur)) { n = exc::HardFault; hfsr |= 1u << 30; }
    if (n == exc::HardFault && cur <= -1) { lockup = "HardFault/NMI 處理期間再次發生錯誤:" + e.reason; return 1; }
    bus.onHardFault(lastFault, n);
    return enterException(n, pc);
}
