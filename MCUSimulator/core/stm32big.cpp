#include "stm32big.h"
#include <cstring>
#include <stdexcept>
#include "gen/l476.inc"
#include "gen/f746.inc"

const PeriphFact& Stm32Big::fact(const std::string& n) const { for (const auto& p : facts.periphs) if (n == p.name) return p; throw std::logic_error("事實表沒有周邊 " + n); }
int Stm32Big::irq(const std::string& n) const { for (const auto& i : facts.irqs) if (n == i.name) return i.n; throw std::logic_error("事實表沒有中斷 " + n); }
Gate Stm32Big::gate(const std::string& n) const {
    const auto& p = fact(n);
    const int apb1 = fam == Family::L4 ? 0x58 : 0x40, apb2 = fam == Family::L4 ? 0x60 : 0x44;
    return {p.enReg, p.enBit, p.rstReg, p.enReg == apb1 || (fam == Family::L4 && p.enReg == 0x5C) ? 1 : p.enReg == apb2 ? 2 : 0};
}
void Stm32Big::timer(const char* n, TimerCfg c) {
    Timer* t = make<Timer>(n, c, gate(n));
    t->onUpdate = [this, name = std::string(n)] { timerTrigger(name); };
    timers.push_back(t);
}
void Stm32Big::common(int ports) {
    cpu.setCore(fam == Family::L4 ? Core::M4 : Core::M7, fam == Family::L4 ? 82 : 98);
    periphEnd = 0xA0002000;
    ppb = add<Ppb>(0xE000E000, "PPB");
    addPages(add<Dwt>(0xE0001000, "DWT"), 0xE0001000, 0x1000); addPages(add<Itm>(0xE0000000, "ITM"), 0xE0000000, 0x1000);
    { auto* f = add<Fpb>(0xE0002000, "FPB"); f->id = fam == Family::L4 ? 0x260 : 0x10000080; addPages(f, 0xE0002000, 0x1000); }
    add<Periph>(0xE0040000, "TPIU");
    gpio.assign(size_t(ports), nullptr);
    usarts.clear();
    for (const auto& p : facts.periphs) {
        const std::string n = p.name;
        if (n.rfind("UART", 0) == 0 || n.rfind("USART", 0) == 0) usarts.push_back(make<Usart>(n, irq(n), gate(n)));
        else if (n.rfind("SPI", 0) == 0) make<Spi>(n, gate(n), irq(n));
        else if (n.rfind("I2C", 0) == 0) make<I2c>(n, gate(n), irq(n + "_EV"), irq(n + "_ER"));
    }
    make<Rng>("RNG", gate("RNG"));
    dacs = make<Dac>("DAC", gate("DAC"));
    make<Iwdg>("IWDG", 32000.0);
    make<Crc>("CRC", gate("CRC"), true);
    for (int c = 1; c <= 2; c++) {
        const std::string n = "DMA" + std::to_string(c);
        std::vector<int> q;
        for (int i = 0; i < (fam == Family::L4 ? 7 : 8); i++) q.push_back(irq(n + (fam == Family::L4 ? "_Channel" + std::to_string(i + 1) : "_Stream" + std::to_string(i))));
        DmaCtl* d = make<DmaCtl>(n, gate(n), fam, c, q);
        dmas.push_back(d);
    }
}
void Stm32Big::complete() {
    for (const auto& p : facts.periphs) {
        bool used = false;
        for (const auto& x : periphs) if (x->base >> 10 == p.base >> 10) used = true;
        if (used) continue;
        Stub* s = make<Stub>(p.name, gate(p.name));
        if (!std::strcmp(p.name, "USBOTG")) addPages(s, p.base, 0x20000);
        if (!std::strcmp(p.name, "ETH")) addPages(s, p.base, 0x1400);
    }
    for (const auto& p : facts.pins) if (Periph* x = find(p.periph)) pinFunctions.push_back({p.port, p.pin, p.af, x, p.signal});
    // DMA 請求表的周邊名稱 → 模型與訊號編號
    std::vector<DmaFact> reqs;
    for (DmaFact d : facts.dmas) {
        const std::string n = d.periph;
        if (n == "LPUART") d.periph = "LPUART1";
        if (n == "DAC1" || n == "DAC2") { d.periph = "DAC"; d.signal = u8(n[3] - '0'); }
        if (n == "ADC1" || n == "ADC2" || n == "ADC3") { d.periph = "ADC"; d.signal = u8(n[3] - '1'); }
        if (Periph* x = find(d.periph); x && !dynamic_cast<Stub*>(x)) reqs.push_back(d);
    }
    for (Dma* d : dmas) { auto* c = static_cast<DmaCtl*>(d); c->requests = reqs; c->lookup = [this](const char* n) { return find(n); }; }
    for (const auto& a : facts.adcs) {
        const std::string n = std::string("P") + char('A' + a.port) + std::to_string(a.pin);
        auto it = analogInputs.begin();
        while (it != analogInputs.end() && it->name != n) ++it;
        if (it == analogInputs.end()) it = analogInputs.insert(it, {n, a.port, a.pin, {}});
        it->channels.push_back({a.adc, a.ch});
    }
    finish();
}

// ================================================================ STM32L476G-DISCO
Stm32l476::Stm32l476() : Stm32Big(l476Facts, Family::L4) {
    chipName = "STM32L476VG"; boardId = "l476g-disco"; boardName = "STM32L476G-DISCO";
    flash.init(0x08000000, 1024 * 1024, 0xFF); sram.init(0x20000000, 96 * 1024, 0); sys.init(0x1FFF0000, 0x8000, 0xFF);
    addMemory("SRAM2", 0x10000000, 32 * 1024);
    Memory* nor = addMemory("QSPI Flash", 0x90000000, 16 * 1024 * 1024, 0xFF, false, false);
    bitBand = true; flashPage = 2048; maxHz = 80000000; zeroWaitHz = 16000000; vref = 3.0;
    auto put = [&](u32 a, u32 v, int n) { for (int i = 0; i < n; i++) sys.data[a - sys.base + u32(i)] = u8(v >> i * 8); };
    put(0x1FFF7590, 0x00340021, 4); put(0x1FFF7594, 0x3438510B, 4); put(0x1FFF7598, 0x20363750, 4);   // UID(虛構)
    put(0x1FFF75E0, 1024, 2); put(0x1FFF7500, 0, 2); put(0x1FFF75A8, 1035, 2); put(0x1FFF75AA, 1655, 2); put(0x1FFF75CA, 1370, 2);

    common(8);
    rcc = add<RccL4>(0x40021000, "RCC"); flashCtl = make<FlashL4>("FLASH");
    syscfg = make<Syscfg>("SYSCFG", gate("SYSCFG"));
    std::vector<int> lines{6, 7, 8, 9, 10, 23, 23, 23, 23, 23, 40, 40, 40, 40, 40, 40, 1, 67, 41, 2, 3, 64, 64};
    exti = add<Exti>(0x40010400, "EXTI", lines, 0xFF820000u);
    for (int i = 0; i < 8; i++) {
        const std::string n = std::string("GPIO") + char('A' + i);
        gpio[size_t(i)] = make<Gpio>(n, i, gate(n), i == 0 ? 0xABFFFFFFu : i == 1 ? 0xFFFFFEBFu : i == 7 ? 0xFu : ~0u, i == 0 ? 0x64000000u : i == 1 ? 0x100u : 0u, i == 0 ? 0x0C000000u : 0u);
    }
    make<Pwr>("PWR", gate("PWR"), fam);
    make<Usart>("LPUART1", irq("LPUART1"), gate("LPUART1"), true); usarts.push_back(static_cast<Usart*>(find("LPUART1")));
    timer("TIM1", {4, 25, 27, true, true}); timer("TIM2", {4, 28, 28, false, false, true}); timer("TIM3", {4, 29, 29}); timer("TIM4", {4, 30, 30});
    timer("TIM5", {4, 50, 50, false, false, true}); timer("TIM6", {0, 54, 54}); timer("TIM7", {0, 55, 55}); timer("TIM8", {4, 44, 46, true, true});
    timer("TIM15", {2, 24, 24, true, true}); timer("TIM16", {1, 25, 25, true, true}); timer("TIM17", {1, 26, 26, true, true});
    adc = add<AdcBlock>(0x50040000, "ADC", gate("ADC1"), fam);
    add<Rtc>(0x40002800, "RTC", 0x90u, 18, 20);
    syscfg->resetValues = {{4, 0x7C000001}};
    rcc->resetValues = {{0x68, 0x11303}, {0x6C, 0x532FF}, {0x70, 0x101}, {0x78, 0xF2FECA3F}, {0x7C, 0x25}, {0x80, 0x01677C01}};
    flashCtl->resetValues = {{0x24, 0xFFFFFFFF}, {0x28, 0xFFFF0000}, {0x2C, 0xFF00FFFF}, {0x30, 0xFF00FFFF}, {0x44, 0xFFFFFFFF}, {0x48, 0xFFFF0000}, {0x4C, 0xFF00FFFF}, {0x50, 0xFF00FFFF}};
    for (u32 i = 0; i < 3; i++) { adc->resetValues[i * 256 + 0x20] = 0x0FFF0000; adc->resetValues[i * 256 + 0x24] = adc->resetValues[i * 256 + 0x28] = 0x00FF0000; }
    lcd = make<LcdGlass>("LCD", gate("LCD"), irq("LCD"));
    add<Dbgmcu>(0xE0042000, "DBGMCU", 0x10076415u);
    QuadSpi* q = make<QuadSpi>("QUADSPI", gate("QUADSPI"), irq("QUADSPI"));
    norChip = std::make_unique<Nor>(*this, nor); q->chip = norChip.get();

    auto i2c = [&](const char* bus, I2cDevice* d) { i2cDevices.push_back({find(bus), std::unique_ptr<I2cDevice>(d)}); };
    i2c("I2C1", new RegI2c(0x94, {{0x01, 0xE3}})); i2cDevices.back().dev->reset(); static_cast<RegI2c*>(i2cDevices.back().dev.get())->incMask = 0x7F;      // CS43L22
    i2c("I2C2", new RegI2c(0x84, {{0x00, 0x7B}, {0x01, 0x01}, {0x02, 0x0B}}));                          // MFX
    Periph* s2 = find("SPI2");
    spiDevices.push_back(std::make_unique<MotionSpi>(s2, 3, 7, std::map<u8, u8>{{0x0F, 0xD4}, {0x27, 0x0F}}));                                        // L3GD20
    spiDevices.push_back(std::make_unique<MotionSpi>(s2, 4, 0, std::map<u8, u8>{{0x0F, 0x41}, {0x27, 0x0F}, {0x2C, 0x09}, {0x2D, 0x40}}));           // LSM303C 加速度:Z = 1 g
    spiDevices.push_back(std::make_unique<MotionSpi>(s2, 2, 0, std::map<u8, u8>{{0x0F, 0x3D}, {0x27, 0x0F}, {0x28, 0x00}, {0x29, 0x02}}));           // LSM303C 磁力
    complete();
}
u32 Stm32l476::analog(int a, int ch) {
    if (a == 1 && ch == 0) return 1655;
    if ((a == 1 || a == 3) && ch == 17) return 1035;                 // 30 °C
    if ((a == 1 || a == 3) && ch == 18) return 1365;                 // VBAT / 3
    return Machine::analog(a, ch);
}

// ================================================================ STM32F746G-DISCO
Stm32f746::Stm32f746() : Stm32Big(f746Facts, Family::F7) {
    chipName = "STM32F746NG"; boardId = "f746g-disco"; boardName = "STM32F746G-DISCO";
    flash.init(0x08000000, 1024 * 1024, 0xFF); flash.alias = 0x00200000; sram.init(0x20000000, 320 * 1024, 0); sys.init(0x1FF00000, 0x10000, 0xFF);
    addMemory("ITCM RAM", 0x00000000, 16 * 1024); addMemory("BKPSRAM", 0x40024000, 4096);
    Memory* ram = addMemory("SDRAM", 0xC0000000, 8 * 1024 * 1024, 0, true, false);
    Memory* nor = addMemory("QSPI Flash", 0x90000000, 16 * 1024 * 1024, 0xFF, false, false);
    maxHz = 216000000; zeroWaitHz = 30000000; cpu.vtorReset = 0x00200000;
    auto put = [&](u32 a, u32 v, int n) { for (int i = 0; i < n; i++) sys.data[a - sys.base + u32(i)] = u8(v >> i * 8); };
    put(0x1FF0F420, 0x00340021, 4); put(0x1FF0F424, 0x3438510B, 4); put(0x1FF0F428, 0x20363750, 4); put(0x1FF0F442, 1024, 2);
    put(0x1FF0F44A, 1502, 2); put(0x1FF0F44C, 943, 2); put(0x1FF0F44E, 1191, 2);

    common(11);
    rcc = add<RccF7>(0x40023800, "RCC"); flashCtl = add<FlashF7>(0x40023C00, "FLASH");
    syscfg = make<Syscfg>("SYSCFG", gate("SYSCFG"), false);
    std::vector<int> lines{6, 7, 8, 9, 10, 23, 23, 23, 23, 23, 40, 40, 40, 40, 40, 40, 1, 41, 42, 62, 76, 2, 3, 93};
    exti = add<Exti>(0x40013C00, "EXTI", lines, 0u);
    for (int i = 0; i < 11; i++) {
        const std::string n = std::string("GPIO") + char('A' + i);
        gpio[size_t(i)] = make<Gpio>(n, i, gate(n), i == 0 ? 0xA8000000u : i == 1 ? 0x280u : 0u, i == 0 ? 0x64000000u : i == 1 ? 0x100u : 0u, i == 0 ? 0x0C000000u : i == 1 ? 0xC0u : 0u);
    }
    make<Pwr>("PWR", gate("PWR"), fam);
    timer("TIM1", {4, 25, 27, true, true}); timer("TIM2", {4, 28, 28, false, false, true}); timer("TIM3", {4, 29, 29}); timer("TIM4", {4, 30, 30});
    timer("TIM5", {4, 50, 50, false, false, true}); timer("TIM6", {0, 54, 54}); timer("TIM7", {0, 55, 55}); timer("TIM8", {4, 44, 46, true, true});
    timer("TIM9", {2, 24, 24}); timer("TIM10", {1, 25, 25}); timer("TIM11", {1, 26, 26}); timer("TIM12", {2, 43, 43}); timer("TIM13", {1, 44, 44}); timer("TIM14", {1, 45, 45});
    adc = add<AdcBlock>(0x40012000, "ADC", Gate{-1, 8, 0x24, 2}, fam);
    add<Rtc>(0x40002800, "RTC", 0x70u, 17, 22);
    rcc->resetValues = {{0x50, 0x7E6791FF}, {0x54, 0xF1}, {0x58, 1}, {0x60, 0x36FEC9FF}, {0x64, 0x04F77F33}};
    make<Fmc>("FMC", gate("FMC"), ram);
    sdmmc = make<Sdmmc>("SDMMC1", gate("SDMMC1"), irq("SDMMC1"));
    ltdc = make<Ltdc>("LTDC", gate("LTDC"), irq("LTDC"));
    addPages(make<Dma2d>("DMA2D", gate("DMA2D"), irq("DMA2D")), 0x4002B000, 0xC00);
    add<Dbgmcu>(0xE0042000, "DBGMCU", 0x10016449u);
    addPages(add<Stub>(0x50000000, "USB_OTG_FS", Gate{0x34, 7, 0x14, 0}), 0x50000000, 0x20000);
    addPages(add<Stub>(0x40040000, "USB_OTG_HS", Gate{0x30, 29, 0x10, 0}), 0x40040000, 0x20000);
    QuadSpi* q = make<QuadSpi>("QUADSPI", gate("QUADSPI"), irq("QUADSPI"));
    norChip = std::make_unique<Nor>(*this, nor); q->chip = norChip.get();

    ts = new Ft5336; i2cDevices.push_back({find("I2C3"), std::unique_ptr<I2cDevice>(ts)});
    i2cDevices.push_back({find("I2C3"), std::make_unique<Wm8994>()});
    gpio[8]->ext[11] = Level::Low;                                  // PI11 按鍵外部下拉
    gpio[2]->ext[13] = Level::High;                                 // microSD 未插卡
    complete();
}
u32 Stm32f746::analog(int a, int ch) {
    if (a == 1 && ch == 17) return 1502;
    if (a == 1 && ch == 18) return reg304() >> 22 & 1 ? 1024 : 943;
    return Machine::analog(a, ch);
}
u32 Stm32f746::reg304() { return adc->reg(0x304); }
void Stm32f746::touch(const std::vector<Ft5336::Point>& p) { ts->points = p; setPin(8, 13, p.empty() ? Level::Low : Level::High); }
void Stm32f746::insertCard(std::shared_ptr<SdCard> c) { if (c) c->powerOn(); sdmmc->card = std::move(c); mark(sdmmc); setPin(2, 13, sdmmc->card ? Level::Low : Level::High); }
bool Stm32f746::displayOn() { return ltdc->on() && pinLevel(8, 12) == Level::High && pinLevel(10, 3) == Level::High; }
