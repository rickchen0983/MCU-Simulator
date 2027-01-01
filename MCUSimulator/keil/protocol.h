// Keil 驅動 (32 位元 DLL) 與模擬器視窗 (64 位元) 之間的協定:具名管道,一問一答,全部為小端序。
#pragma once
#include <cstdint>

namespace keil {
#ifndef MCUSIM_PIPE                                                 // 測試時可改名,不與使用中的模擬器衝突
#define MCUSIM_PIPE "mcusim-keil"
#endif
constexpr char PipeName[] = MCUSIM_PIPE;                            // \\.\pipe\mcusim-keil
constexpr uint32_t Magic = 0x3153434D, Version = 2, MaxData = 1u << 20;

enum Cmd : uint32_t {
    Hello = 1,      // a=協定版本,資料=Keil 專案的晶片名稱 → 換成對應的板子、停止並重置;回覆板子名稱
    Read,           // a=位址 b=長度 → 資料
    Write,          // a=位址,資料
    Program,        // a=位址 b=1 先抹除所在的頁,資料(寫入 Flash)
    GetRegs,        // → Regs
    SetReg,         // a=編號(見 Cpu::debugWrite;32~63 = S0~S31,64 = FPSCR)b=值
    Reset,
    Step,           // a=指令數 → Status
    Go,             // a=暫時中斷點 (1 = 無),資料=BreakSpec[]
    Halt,
    GetStatus,      // → Status + 文字
    Symbols,        // 資料=執行檔路徑 (UTF-8):讓模擬器視窗也能顯示函式名稱
    Bye,            // a=1 重置後執行(只燒錄、沒有除錯時)
    SetBreak,       // 執行中變更中斷點,不停止程式:a=位址 b=1 加入、0 移除;a=~0 b=0 全部移除
};
struct Request { uint32_t magic, cmd, a, b, len; };
struct Reply { uint32_t error, len; };                              // error != 0 時資料為錯誤訊息 (UTF-8)
struct BreakSpec { uint32_t addr, size, type; };                    // type:0 執行,1 讀,2 寫,3 讀寫
struct Regs { uint32_t r[16], xpsr, msp, psp, control, primask, basepri, faultmask, hasFpu, s[32], fpscr, pad; uint64_t cycles, ps; };
enum Why : uint32_t { None, Break, Watch, Fault, Lockup, Bkpt, Exit, Paused };
struct Status { uint32_t running, why, pc, watch; uint64_t cycles, ps; };
static_assert(sizeof(Regs) == 248 && sizeof(Status) == 32);
}
