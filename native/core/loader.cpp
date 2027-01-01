#include "loader.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <stdexcept>

const Symbol* Image::find(const std::string& n) const {
    for (const auto& s : symbols) if (s.name == n) return &s;
    return nullptr;
}
std::string Image::at(u32 a) const {
    for (const auto& s : symbols) {
        if (s.type != Symbol::Func || a < s.addr || a >= s.addr + std::max(s.size, 2u)) continue;
        if (a == s.addr) return s.name;
        char b[16]; std::snprintf(b, sizeof b, "+0x%x", a - s.addr);
        return s.name + b;
    }
    return "";
}

namespace {
[[noreturn]] void bad(const std::string& s) { throw std::runtime_error(s); }

Image loadHex(const std::vector<u8>& f) {
    Image img; img.format = "HEX";
    u32 base = 0; int line = 0; bool eof = false;
    for (size_t p = 0; p < f.size() && !eof;) {
        size_t e = p;
        while (e < f.size() && f[e] != '\n') e++;
        std::string s(f.begin() + long(p), f.begin() + long(e));
        p = e + 1; line++;
        while (!s.empty() && std::isspace(u8(s.back()))) s.pop_back();
        if (s.empty()) continue;
        const std::string where = "HEX 第 " + std::to_string(line) + " 行:";
        if (s[0] != ':' || s.size() < 11 || s.size() % 2 == 0 || !std::all_of(s.begin() + 1, s.end(), [](char c) { return std::isxdigit(u8(c)); })) bad(where + "格式錯誤");
        std::vector<u8> b;
        for (size_t i = 1; i < s.size(); i += 2) b.push_back(u8(std::stoul(s.substr(i, 2), nullptr, 16)));
        if (b.size() != b[0] + 5u) bad(where + "長度不符");
        u8 sum = 0; for (u8 x : b) sum = u8(sum + x);
        if (sum) bad(where + "校驗和錯誤");
        const u8 type = b[3];
        if ((type == 2 || type == 4) && b[0] != 2) bad(where + "長度不符");
        if (type == 0) {
            const u32 a = base + (u32(b[1]) << 8 | b[2]);
            auto& v = img.segments;
            if (v.empty() || v.back().addr + v.back().data.size() != a) v.push_back({a, {}});
            v.back().data.insert(v.back().data.end(), b.begin() + 4, b.end() - 1);
        } else if (type == 1) eof = true;
        else if (type == 2) base = (u32(b[4]) << 8 | b[5]) << 4;
        else if (type == 4) base = u32(b[4]) << 24 | u32(b[5]) << 16;
        else if (type != 3 && type != 5) bad(where + "不支援的記錄類型");
    }
    if (!eof) bad("HEX 缺少結尾記錄,檔案可能不完整");
    if (img.segments.empty()) bad("HEX 沒有任何資料");
    return img;
}

/// .ARM.attributes:只取 CPU 架構與 FPU 版本
void attributes(const u8* p, size_t n, Image& img) {
    size_t i = 1 + 4 + 6 + 1 + 4;                       // 'A'、長度、"aeabi\0"、Tag_File、長度
    if (n < i || p[0] != 'A' || std::memcmp(p + 5, "aeabi", 6)) return;
    auto leb = [&] { u32 v = 0; for (int sh = 0; i < n; sh += 7) { const u8 b = p[i++]; if (sh < 32) v |= u32(b & 127) << sh; if (!(b & 128)) break; } return v; };
    auto str = [&] { while (i < n && p[i]) i++; i++; };
    while (i < n) {
        const u32 tag = leb();
        if (tag == 4 || tag == 5 || (tag > 32 && tag % 2)) { str(); continue; }
        const u32 v = leb();
        if (tag == 32) str();
        if (tag == 6) img.cpuArch = int(v); else if (tag == 10) img.fpArch = int(v);
    }
}

Image loadElf(const std::vector<u8>& f) {
    auto need = [&](u64 off, u64 n) { if (off + n > f.size()) bad("ELF 檔案不完整"); };
    auto w = [&](u64 o) { need(o, 4); u32 v; std::memcpy(&v, &f[o], 4); return v; };
    auto h = [&](u64 o) { need(o, 2); u16 v; std::memcpy(&v, &f[o], 2); return v; };
    need(0, 52);
    if (f[4] != 1 || f[5] != 1) bad("只支援 32 位元 little-endian ELF");
    if (h(18) != 40) bad("這不是 ARM 的 ELF 檔");
    if (h(16) != 2) bad("請載入連結完成的執行檔,而不是 .o 目的檔");
    Image img; img.format = "ELF";
    const u32 phoff = w(28), shoff = w(32); const u16 phes = h(42), phn = h(44), shes = h(46), shn = h(48);
    for (int i = 0; i < phn; i++) {
        const u64 p = u64(phoff) + u64(i) * phes; const u32 size = w(p + 16), off = w(p + 4);
        if (w(p) != 1 || !size) continue;
        need(off, size);
        img.segments.push_back({w(p + 12), {f.begin() + long(off), f.begin() + long(off + size)}});
    }
    for (int i = 0; i < shn; i++) {
        const u64 s = u64(shoff) + u64(i) * shes;
        if (w(s + 4) == 0x70000003) { need(w(s + 16), w(s + 20)); attributes(f.data() + w(s + 16), w(s + 20), img); }
        if (w(s + 4) != 2) continue;
        const u32 off = w(s + 16), size = w(s + 20), str = w(u64(shoff) + u64(w(s + 24)) * shes + 16);
        for (u64 o = off; o + 16 <= u64(off) + size; o += 16) {
            need(o, 16);
            const int type = f[o + 12] & 15; const u16 sec = h(o + 14);
            if (!sec || sec >= 0xFF00 || type > 2) continue;
            std::string name;
            for (u64 e = u64(str) + w(o); e < f.size() && f[e]; e++) name += char(f[e]);
            if (name.empty() || name[0] == '$') continue;
            img.symbols.push_back({type == 2 ? w(o + 4) & ~1u : w(o + 4), w(o + 8), name, type == 2 ? Symbol::Func : type == 1 ? Symbol::Object : Symbol::Label});
        }
    }
    if (img.segments.empty()) bad("ELF 沒有可載入的區段");
    return img;
}
}

Image loadImage(const std::vector<u8>& f, const std::string& name) {
    if (f.empty()) bad("檔案是空的");
    if (f.size() > 4 && !std::memcmp(f.data(), "\x7F" "ELF", 4)) return loadElf(f);
    std::string ext = name.substr(name.find_last_of('.') == std::string::npos ? name.size() : name.find_last_of('.'));
    for (char& c : ext) c = char(std::tolower(u8(c)));
    if (ext == ".hex" || ext == ".ihex") return loadHex(f);
    if (ext == ".bin") { Image img; img.format = "BIN"; img.segments = {{0x08000000, f}}; return img; }
    bad("無法辨識的格式,請使用 .elf / .axf / .hex / .bin");
}
