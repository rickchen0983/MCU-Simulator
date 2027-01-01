#include "devices.h"
#include <algorithm>

u8 Ft5336::value(u8 a) {
    if (a == 2) return u8(points.size());
    const size_t i = size_t(a - 3) / 6, f = size_t(a - 3) % 6;
    if (a >= 3 && i < points.size() && i < 5) {                     // 板上觸控面板的 X/Y 與 LCD 對調
        const int x = points[i].y, y = points[i].x;
        switch (f) { case 0: return u8(0x80 | x >> 8); case 1: return u8(x); case 2: return u8(i << 4 | size_t(y >> 8)); case 3: return u8(y); }
    }
    return r[a];
}
bool Wm8994::write(u8 v) {
    if (n < 2) { ptr = u16(ptr << 8 | v); n++; return true; }
    if (n++ & 1) { const u16 x = u16(hi << 8 | v); if (ptr == 0) reset(); else r[ptr] = x; ptr++; } else hi = v;
    return true;
}
u8 Wm8994::read() {
    const auto it = r.find(ptr); const u16 x = it == r.end() ? 0 : it->second;
    if (n++ & 1) { ptr++; return u8(x); }
    return u8(x >> 8);
}
u32 MotionSpi::transfer(u32 tx, int) {
    if (n++ == 0) { cmd = u8(tx); return 0xFF; }
    const u8 a = u8((cmd & 0x3F) + n - 2) & 127;
    if (cmd & 0x80) return r[a];
    if (!init.count(a)) r[a] = u8(tx);
    return 0xFF;
}

u32 Nor::status() { return (m.cycles < busyUntil ? 1 : 0) | (wel ? 2 : 0); }
std::vector<u8> Nor::read(u8 cmd, u32 a, u32 len) {
    std::vector<u8> o(len, 0xFF);
    auto fill = [&](std::initializer_list<u8> v) { size_t i = 0; for (u8 x : v) { if (i >= len) break; o[i++] = x; } };
    const u32 size = mem->size();
    switch (cmd) {
    case 0x9E: case 0x9F: case 0xAF: fill({0x20, 0xBA, 0x18, 0x10}); break;
    case 0x05: std::fill(o.begin(), o.end(), u8(status())); break;
    case 0x70: std::fill(o.begin(), o.end(), u8(status() & 1 ? 0 : 0x80)); break;
    case 0x85: std::fill(o.begin(), o.end(), vcr); break;
    case 0x65: std::fill(o.begin(), o.end(), evcr); break;
    case 0xB5: break;
    case 0x03: case 0x0B: case 0x3B: case 0xBB: case 0x6B: case 0xEB: case 0x0D: case 0x3D: case 0xBD: case 0x6D: case 0xED:
        if (status() & 1) m.log("nor-busy", "QSPI Flash 忙碌時讀取,資料無效");
        else for (u32 i = 0; i < len; i++) o[i] = mem->data[(a + i) % size];
        break;
    default: m.log("nor" + std::to_string(cmd), "QSPI Flash 收到尚未支援的讀取指令 0x" + hexN(cmd, 2));
    }
    return o;
}
void Nor::command(u8 cmd, u32 a, const std::vector<u8>& d) {
    const u32 size = mem->size();
    auto busy = [&](double sec) { busyUntil = m.cycles + u64(sec * m.rcc->hclk); wel = false; };
    auto erase = [&](u32 len, double sec) {
        if (!wel) { m.log("nor-wel", "QSPI Flash 未先送 WRITE ENABLE 就抹除或燒錄,指令被忽略"); return; }
        const u32 s = a % size & ~(len - 1); std::fill_n(mem->data.begin() + s, len, u8(0xFF)); mem->code.clear(); m.memoryChanged(); busy(sec);
    };
    if ((status() & 1) && cmd != 0x66 && cmd != 0x99) { m.log("nor-busy2", "QSPI Flash 忙碌時送出指令,指令被忽略"); return; }
    switch (cmd) {
    case 0x66: ext = true; return;
    case 0x99: if (ext) reset(); return;
    case 0x06: wel = true; return;
    case 0x04: wel = false; return;
    case 0x01: case 0xB1: case 0x50: wel = false; return;
    case 0x81: if (wel && !d.empty()) vcr = d[0]; wel = false; return;
    case 0x61: if (wel && !d.empty()) evcr = d[0]; wel = false; return;
    case 0x20: erase(4096, 0.25); return;
    case 0xD8: erase(65536, 0.7); return;
    case 0xC7: a = 0; erase(size, 5); return;
    case 0x02: case 0xA2: case 0xD2: case 0x32: case 0x12:
        if (!wel) { erase(1, 0); return; }
        for (size_t i = 0; i < d.size(); i++) mem->data[((a & ~0xFFu) | ((a + u32(i)) & 0xFF)) % size] &= d[i];
        mem->code.clear(); m.memoryChanged(); busy(0.0005);
        return;
    default: m.log("nor" + std::to_string(cmd), "QSPI Flash 收到尚未支援的指令 0x" + hexN(cmd, 2));
    }
}
