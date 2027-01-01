#pragma once
#include "cpu.h"
struct Segment { u32 addr; std::vector<u8> data; };
struct Symbol { u32 addr, size; std::string name; enum Type { Label, Object, Func } type; };
struct Image {
    std::string format;
    std::vector<Segment> segments;
    std::vector<Symbol> symbols;
    int cpuArch = 0, fpArch = 0;                        // ELF 的 Tag_CPU_arch / Tag_FP_arch,不明時為 0
    const Symbol* find(const std::string& name) const;
    std::string at(u32 addr) const;                     // "main+0x12";沒有符號時為空字串
};
/// 載入 ELF / Intel HEX / BIN;失敗時丟出 std::runtime_error
Image loadImage(const std::vector<u8>& file, const std::string& name);
