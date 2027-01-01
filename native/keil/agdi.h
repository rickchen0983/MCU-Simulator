// Keil µVision 除錯驅動介面 (AGDI) 中本驅動用到的部分。
// 依公開文件 AN173 / AN145 的說明自行宣告,只含需要的常數與資料配置;32 位元、cdecl。
#pragma once
#include <windows.h>
#include <cstdint>
#define AGDI_EXPORT extern "C" __declspec(dllexport)

namespace agdi {
using Callback = uint32_t (*)(uint32_t code, void* p);
enum Error : uint32_t { Ok = 0, NoAccess = 1, ReadFailed = 2, InvalidOp = 3, ReadOnly = 4, WriteFailed = 5, NoTarget = 7 };

// AG_Init:高位元組為類別
enum : uint16_t { InitFeatures = 0x100, GetFeature = 0x200, InitItem = 0x300, ExecItem = 0x400 };
enum Item : uint16_t { MainWindow = 0x0A, BpHead = 0x0E, CurPc = 0x0F, UserMsg = 0x11, SetCallback = 0x12, FlashInit = 0x13, FlashStart = 0x14, StartLoad = 0x21, EndLoad = 0x22 };
enum Exec : uint16_t { Uninit = 0x0C, ResetTarget = 0x0D, StopRequest = 0x41 };
enum FeatureBit : uint32_t { MemAccR = 1u << 0, ResetR = 1u << 6 };     // 功能位元 n 對應 GetFeature 的子編號 n+1
// 回呼
enum Cb : uint32_t { CbTrueExpr = 1, CbProgress = 2, CbInitRegView = 3, CbExecCmd = 4, CbGetFlashParam = 15, CbExecHook = 32 };
constexpr WPARAM MsgCommandLine = 0x0C;                                 // 寫到 Command 視窗

enum BpInfo : uint16_t { BpQuery = 1, BpDisableAll = 5, BpKillAll = 6, BpExQuery = 7, BpEnable = 8, BpDisable = 9, BpKill = 0x0A, BpSet = 0x0B, BpCanHandle = 0x0C, BpAddrValid = 0x10 };
enum BreakFunc : uint16_t { BfLink = 1, BfUnlink = 2, BfChange = 4, BfAccept = 5, BfClearAttr = 6, BfSetAttr = 7, BfGetHead = 8 };
enum BreakType { AddressBreak = 0, ConditionalBreak = 1, AccessBreak = 2 };
enum GoStep : uint16_t { StopRun = 1, NStep = 2, GoTilAddr = 3, GoForBreak = 4, WaitForBreak = 5 };
enum Access : uint16_t { Read = 1, Write = 2, WriteOpcode = 3, ReadOpcode = 4, FlashWrite = 0x0A, FlashVerify = 0x0B, FlashErase = 0x0C, FlashRun = 0x0D, ReadFpu = 0x1A, WriteFpu = 0x1B, ReadSec = 0x1C, ReadExt = 0x1E };
enum MemAtt : uint16_t { MemMap = 1, GetAtt = 2, SetAtt = 3, GetAttSegment = 4, ClearCoverage = 5 };
enum Attr : uint32_t { AtExec = 1, AtRead = 2, AtWrite = 4, AtWatch = 8, AtBreak = 0x400, AtBpDisabled = 0x800 };   // 奇數半字組的 0x100 以上位元左移 16

#pragma pack(push, 1)
struct Addr { uint32_t adr, err, len; uint16_t space; };
struct Breakpoint {
    Breakpoint *next, *prev;
    uint32_t type : 4, enabled : 1, recalc : 1, objects : 1, : 25;
    uint32_t adr, space; void* vtr;
    uint32_t tsize, many; uint16_t acc, bitPos; uint32_t number; int32_t rcount, ocount;
    void* expr; char *cmd, *line, *file; uint32_t lineNo; uint8_t opcode[8];
};
union Value { uint32_t u32; uint64_t u64; float f32; double f64; void* p; };
struct RegGroup { uint8_t desc, expand; const char* name; };
struct RegItem { uint8_t desc; uint16_t group, item; char name[16]; uint8_t isPc, canChange, highlight, redraw; char text[32]; Value v; };
struct RegView { int32_t groups, items; RegGroup* group; RegItem* item; void (*get)(RegItem*, int); int32_t (*set)(RegItem*, Value*); };
struct CoreRegs { uint32_t r[16], xpsr, msp, psp, dsp; uint8_t primask, basepri, faultmask, control; int64_t cycles; };
struct FpuRegs { uint32_t s[32], fpscr; };
struct FlashBlock { uint32_t start, many; uint8_t* image; uint32_t total, stop : 1, : 31, res[16]; };
struct Progress { int32_t job, pos, low, high; const char *label, *text; };
#pragma pack(pop)
struct LoadParams { char file[512]; uint8_t incremental, noCode, res[32]; };
static_assert(sizeof(void*) != 4 || (sizeof(Addr) == 14 && sizeof(RegItem) == 65 && sizeof(CoreRegs) == 92 && sizeof(FpuRegs) == 132 && sizeof(FlashBlock) == 84));

/// 除錯工作階段設定(只宣告到晶片名稱為止)
struct DebugBlock {
    char mainDll[260], periDll[260], mainArgs[260], periArgs[260], targDll[260], targArgs[1024], targKey[260];
    char* projectPath; char app[260], ini[260], fnc[260];
    void* lists[8]; uint32_t flags; void* mem34[2];
    char rtxDll[260], rtxArgs[1024], rtxKey[260];
    uint8_t ranges[12][9]; uint8_t misc[4]; uint32_t clock; char vendor[64], device[64];
};
}
