// 開發板清單與建立
#include "stm32f030.h"
#include "stm32big.h"
#include "loader.h"
#include <stdexcept>
#include <utility>

const std::vector<BoardInfo>& boardList() {
    static const std::vector<BoardInfo> l = {
        {"nucleo-f030", "Nucleo-F030R8", "STM32F030R8"}, {"l476g-disco", "STM32L476G-DISCO", "STM32L476VG"}, {"f746g-disco", "STM32F746G-DISCO", "STM32F746NG"}};
    return l;
}
std::unique_ptr<Machine> createMachine(const std::string& b) {
    if (b == "nucleo-f030" || b == "f030") return std::make_unique<Stm32f030>();
    if (b == "l476g-disco" || b == "l476") return std::make_unique<Stm32l476>();
    if (b == "f746g-disco" || b == "f746") return std::make_unique<Stm32f746>();
    std::string all;
    for (const auto& x : boardList()) all += std::string(all.empty() ? "" : "、") + x.id;
    throw std::runtime_error("不支援的開發板:" + b + "(可用:" + all + ")");
}
/// 韌體引用的周邊位址(常數池與 MOVW/MOVT)。F746 有專屬區段,L476/F030 的 GPIO 在 0x48000000~
static std::pair<int, int> countPeriphRefs(const Image& img) {
    // USART1/6、GPIOC~D、GPIOF~H、GPIOJ~K、RCC/FLASH、DMA1/2:這些位址在 L476 與 F030 上沒有周邊
    static constexpr u32 only7[][2] = {{0x40011000, 0x40011800}, {0x40020800, 0x40021000}, {0x40021400, 0x40022000}, {0x40022400, 0x40022C00}, {0x40023800, 0x40024000}, {0x40026000, 0x40026800}};
    int f7 = 0, l4 = 0;
    auto see = [&](u32 a) { for (const auto& r : only7) if (a >= r[0] && a < r[1]) f7++; if (a >= 0x48000000 && a < 0x48002000) l4++; };
    for (const auto& s : img.segments) {
        if (s.addr >> 24 != 0x08 && s.addr >> 20 != 0x002) continue;
        const u8* d = s.data.data(); const size_t n = s.data.size();
        for (size_t i = (4 - s.addr % 4) % 4; i + 4 <= n; i += 4) see(loadLe(d + i, 4));
        for (size_t i = s.addr % 2; i + 8 <= n; i += 2) {
            const u32 a = loadLe(d + i, 2), b = loadLe(d + i + 2, 2), c = loadLe(d + i + 4, 2), e = loadLe(d + i + 6, 2);
            if ((a & 0xFBF0) != 0xF240 || (c & 0xFBF0) != 0xF2C0 || (b | e) & 0x8000 || (b ^ e) & 0xF00) continue;
            auto imm = [](u32 h, u32 l) { return (h & 15) << 12 | (h >> 10 & 1) << 11 | (l >> 12 & 7) << 8 | (l & 255); };
            see(imm(c, e) << 16 | imm(a, b));
        }
    }
    return {f7, l4};
}
std::string guessBoard(const Image& img) {
    u32 sp = 0;
    for (const auto& s : img.segments)
        if ((s.addr == 0x08000000 || s.addr == 0x00200000) && s.data.size() >= 8) { sp = loadLe(s.data.data(), 4); if (s.addr == 0x00200000) return "f746g-disco"; }
    const bool v6 = img.cpuArch == 11 || img.cpuArch == 12, v7 = img.cpuArch == 10 || img.cpuArch == 13;
    if (v6) return sp <= 0x20002000 ? "nucleo-f030" : "";
    const auto [f7, l4] = countPeriphRefs(img);
    if (f7 > 2 * l4) return "f746g-disco";
    if (sp > 0x20018000 && sp <= 0x20050000 && l4 <= 2 * f7) return "f746g-disco";
    // F030 只有 32 個中斷;之後仍是處理函式位址時,就是 M4/M7 的向量表
    int extra = 0;
    for (const auto& s : img.segments)
        if (s.addr == 0x08000000) for (size_t i = 48; i < 98 && i * 4 + 4 <= s.data.size(); i++) { const u32 v = loadLe(s.data.data() + i * 4, 4); extra += v & 1 && v >> 20 == 0x080; }
    if (!img.cpuArch && extra >= 25 && sp <= 0x20018000) return "l476g-disco";
    if (sp >> 16 == 0x1000) return "l476g-disco";
    if (v7 && img.fpArch >= 7) return "f746g-disco";
    if (sp > 0x20002000 && sp <= 0x20018000) return "l476g-disco";
    if (v7) return img.fpArch == 5 || img.fpArch == 6 ? "l476g-disco" : "";
    return sp > 0x20000000 && sp <= 0x20002000 && !img.cpuArch ? "nucleo-f030" : "";
}
std::string functionName(const PinFunction& f) {
    static const char* const uart[] = {"TX", "RX"}; static const char* const spi[] = {"MOSI", "MISO", "SCK", "NSS"}; static const char* const i2c[] = {"SCL", "SDA"};
    const int s = f.signal; std::string n = f.periph->name + " ";
    if (dynamic_cast<Usart*>(f.periph)) return n + (s < 2 ? uart[s] : "");
    if (dynamic_cast<Spi*>(f.periph)) return n + (s < 4 ? spi[s] : "");
    if (dynamic_cast<I2c*>(f.periph)) return n + (s < 2 ? i2c[s] : "");
    if (dynamic_cast<Timer*>(f.periph)) return n + "CH" + std::to_string(s % 4 + 1) + (s >= 4 ? "N" : "");
    return f.periph->name;
}
double pinDuty(Machine& m, int port, int pin) {
    if (m.gpio[size_t(port)]->mode(pin) == 2) if (const PinFunction* f = m.function(port, pin)) if (auto* t = dynamic_cast<Timer*>(f->periph)) return t->duty(f->signal);
    return m.pinLevel(port, pin) == Level::High;
}
