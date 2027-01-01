// Cortex-M0 (ARMv6-M) 與 Cortex-M4F / M7F (ARMv7E-M + 單精度 FPU) 核心:預先解碼、指令執行、例外與 NVIC 優先權。
// ARMv7-M 專屬的部分在 cpu_v7.cpp。
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
using i32 = int32_t; using i64 = int64_t;

/// cfsr:ARMv7-M 的錯誤類別(CFSR 位元);0 表示資料存取的 BusFault
struct Fault { std::string reason; u32 addr; u32 cfsr = 0; };
namespace cfsr { enum : u32 { IBusErr = 1u << 8, PrecisErr = 1u << 9, BfarValid = 1u << 15, UndefInstr = 1u << 16, InvState = 1u << 17, InvPc = 1u << 18, NoCp = 1u << 19, Unaligned = 1u << 24, DivByZero = 1u << 25 }; }
std::string hex8(u32 v); std::string hexN(u32 v, int digits);

namespace exc { enum : int { Reset = 1, NMI = 2, HardFault = 3, MemManage = 4, BusFault = 5, UsageFault = 6, SVC = 11, PendSV = 14, SysTick = 15, Irq0 = 16 }; }

class Machine;

/// 解碼後的指令。op == 0 表示尚未解碼。
struct Insn { u8 op = 0, d = 0, n = 0, m = 0; u32 imm = 0; u8 a = 0, b = 0, c = 0, len = 2; };
enum class Core { M0, M4, M7 };

struct CallFrame { u32 ret, sp, target; int exc; };
struct FaultInfo { std::string reason; u32 addr = 0, pc = 0; bool valid = false; };

class Cpu {
public:
    static constexpr int MaxExc = 128;
    explicit Cpu(Machine& bus) : bus(bus) { clear(); }

    u32 r[16];                       // r[15] 為目前指令位址
    u32 N, Z, C, V, T;
    u32 Q, GE, it;                   // ARMv7E-M:飽和旗標、SIMD 旗標、IT 狀態
    Core core = Core::M0; bool v7 = false;
    void setCore(Core c, int irqs);
    u32 primask, spsel, otherSp, scr;
    int ipsr;
    u32 basepri, faultmask, npriv, fpca, vtor, vtorReset = 0, prigroup, ccr, shcsr, cfsrReg, hfsr, mmfar, bfar, cpacr, fpccr, fpcar, fpdscr;
    u32 prioMask = 0xC0;             // 實作的優先權位元
    std::array<u32, 32> s; u32 fpscr;
    bool dirty;                      // 自上次檢查後有可觀察的變化(供空轉迴圈快轉判斷)
    bool spinSkip = true;
    u8 pend[MaxExc], active[MaxExc], enable[MaxExc];
    int prio[MaxExc];
    int numExc = 48;
    enum Sleep { Awake, Wfi, Wfe } sleeping;
    bool event, irqCheck, tailChain;
    std::string lockup;
    FaultInfo lastFault;
    std::vector<CallFrame> calls;
    u64 instrs;

    void clear();
    void reset();
    u32 xpsr() const { return N << 31 | Z << 30 | C << 29 | V << 28 | Q << 27 | (it & 3) << 25 | T << 24 | GE << 16 | (it >> 2) << 10 | u32(ipsr); }
    u32 msp() const { return spsel ? otherSp : r[13]; }
    u32 psp() const { return spsel ? r[13] : otherSp; }

    bool maskIrq = false;            // 除錯器單步時暫不進入 PendSV、SysTick 與外部中斷(同 DHCSR.C_MASKINTS)
    void debugWrite(int n, u32 v);   // 除錯器寫入暫存器:0~15、16=xPSR、17=MSP、18=PSP、20=CONTROL、21~23=PRIMASK/BASEPRI/FAULTMASK
    u32 control() const { return npriv | spsel << 1 | fpca << 2; }
    void setPending(int n);
    void clearPending(int n) { pend[n] = 0; }
    void attention();                // 要求主迴圈離開快速路徑
    int service();                   // 處理喚醒與中斷,回傳週期
    int step();                      // 執行一道指令,回傳週期
    void runFast();                  // 連續執行到 bus.limit(至少一道指令)
    static Insn decode(u16 op, u16 op2, bool v7 = false);
    void prioChanged() { grpMask = v7 ? 0xFFu << (prigroup + 1) & 0xFF : 0xFF; }
    bool privileged() const { return ipsr || !npriv; }

private:
    Machine& bus;
    u32 npc = 0, grpMask = 0xFF, itSaved = 0;
    struct { u32 pc = 1; u32 r[16]{}; u32 flags = 0; u64 cyc = 0, ins = 0; } spin;

    int execPrio(bool ignorePrimask) const;
    int nextPending(bool ignorePrimask) const;
    int enterException(int n, u32 ret);
    int exceptionReturn(u32 val);
    int branchX(u32 v);
    void setSpsel(u32 s);
    void setFlags(u32 v) { N = v >> 31; Z = v >> 30 & 1; C = v >> 29 & 1; V = v >> 28 & 1; }
    void pushCall(u32 ret, u32 sp, u32 target, int e);
    void popCall(u32 target, u32 sp);
    int exec(const Insn& i, u32 pc);
    template <bool V7> void loop();
    int execIt(const Insn& i, u32 pc);
    int exec32(const Insn& i, u32 pc);
    int execFp(const Insn& i, u32 pc);
    static Insn decode32(u32 w);
    static Insn decodeFp(u32 w);
    void spinCheck(u32 pc);
    int group(int n) const { const int p = prio[n]; return p < 0 ? p : p & int(grpMask); }
    u32 alu(u32 op, bool S, u32 x, u32 y, u32 carry);
    void writeMsr(u32 sysm, u32 mask, u32 v); u32 readMrs(u32 sysm) const;
    int takeFault(const Fault& e, u32 pc);
    u32 fpNan(u32 a, u32 b); u32 fpIn(u32 a) const; u32 fpOut(float r, u32 a, u32 b); u32 fpFma(u32 a, u32 b, u32 c); void fpCmp(u32 a, u32 b);
    u32 fpToInt(double v, int mode, bool sgn, int bits); double fpRound(double v, int mode) const;
    u32 exAddr = 0; bool exOn = false;
    int onFault(const Fault& e, u32 pc);

    u32 add(u32 a, u32 b, u32 c) {
        u64 u = u64(a) + b + c; u32 x = u32(u);
        N = x >> 31; Z = x == 0; C = u32(u >> 32); V = ((a ^ x) & (b ^ x)) >> 31;
        return x;
    }
    u32 nz(u32 v) { N = v >> 31; Z = v == 0; return v; }
    u32 lsl(u32 v, u32 n) { if (!n) return v; if (n > 32) { C = 0; return 0; } C = v >> (32 - n) & 1; return n == 32 ? 0 : v << n; }
    u32 lsr(u32 v, u32 n) { if (!n) return v; if (n > 32) { C = 0; return 0; } C = v >> (n - 1) & 1; return n == 32 ? 0 : v >> n; }
    u32 asr(u32 v, u32 n) { if (!n) return v; if (n > 31) { C = v >> 31; return C ? ~0u : 0; } C = v >> (n - 1) & 1; return u32(i32(v) >> n); }
    bool cond(int c) const;
};
