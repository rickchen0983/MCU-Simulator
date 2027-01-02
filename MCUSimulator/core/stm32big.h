// STM32L476 / F746 共用的組裝流程:由事實表建立周邊、腳位複用、DMA 請求與 ADC 通道
#pragma once
#include "devices.h"
#include "periph_stm32.h"
#include "sdcard.h"

class Stm32Big : public Machine {
public:
    Stm32Big(const ChipFacts& f, Family fam) : facts(f), fam(fam) {}
    void timerTrigger(const std::string& t) override { if (adc) adc->trigger(t); if (dacs) dacs->trigger(t); }
    AdcBlock* adc = nullptr; Dac* dacs = nullptr;
protected:
    std::unique_ptr<Nor> norChip;
    const ChipFacts& facts; const Family fam;
    const PeriphFact& fact(const std::string& n) const;
    Gate gate(const std::string& n) const;
    int irq(const std::string& n) const;
    template <class T, class... A> T* make(const std::string& n, A&&... a) { return add<T>(fact(n).base, n, std::forward<A>(a)...); }
    void common(int ports);                                         // 兩系列共同的周邊
    void timer(const char* name, TimerCfg c);
    void complete();                                                // 其餘周邊以 Stub 補上,連接腳位與 DMA
};

/// STM32L476G-DISCO (MB1184)
class Stm32l476 : public Stm32Big {
public:
    Stm32l476();
    u32 analog(int adc, int ch) override;
    LcdGlass* lcd = nullptr;
};
/// STM32F746G-DISCO (MB1191)
class Stm32f746 : public Stm32Big {
public:
    Stm32f746();
    u32 analog(int adc, int ch) override;
    void touch(const std::vector<Ft5336::Point>& p);                // LCD 座標;空的表示放開
    /// 合成螢幕畫面;顯示器未開啟時為全黑
    void screen(std::vector<u32>& px, int& w, int& h) { w = 480; h = 272; if (displayOn()) ltdc->render(px, w, h); else px.assign(480 * 272, 0xFF000000u); }
    bool displayOn();                                               // LTDC 啟用且 LCD_DISP、背光皆開
    void insertCard(std::shared_ptr<SdCard> c);                     // microSD 插卡;空指標表示退卡
    Ltdc* ltdc = nullptr; Sdmmc* sdmmc = nullptr;
private:
    Ft5336* ts = nullptr; u32 reg304();
};
