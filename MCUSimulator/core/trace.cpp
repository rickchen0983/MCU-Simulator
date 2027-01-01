#include "trace.h"
#include <algorithm>
#include <cmath>

void TraceChannel::record(Level l, u64 ps) {
    if (!edges.empty()) {
        if (edges.back().level == l) return;
        if (edges.back().ps == ps && edges.size() > 1) {   // 同一時刻的多次變化只留最後結果
            edges.pop_back();
            if (edges.back().level == l) return;
        }
    }
    edges.push_back({ps, l});
}
Level TraceChannel::at(u64 ps) const {
    auto it = std::upper_bound(edges.begin(), edges.end(), ps, [](u64 t, const Edge& e) { return t < e.ps; });
    return it == edges.begin() ? Level::Z : std::prev(it)->level;
}

std::vector<UartByte> decodeUart(const TraceChannel& ch, const UartFormat& f, u64 endPs) { UartDecoder d(f); d.feed(ch, endPs); return std::move(d.out); }
void UartDecoder::feed(const TraceChannel& ch, u64 endPs) {
    if (f.baud <= 0) return;
    const double bit = 1e12 / f.baud;
    const Level idle = f.invert ? Level::Low : Level::High, start = f.invert ? Level::High : Level::Low;
    const int frameBits = f.bits + (f.parity != 'N');
    for (size_t& i = next; i < ch.edges.size(); i++) {
        const Edge& e = ch.edges[i];
        if (e.level != start || ch.edges[i - 1].level != idle || e.ps < busyUntil) continue;
        auto sample = [&](double n) { return ch.at(e.ps + u64(n * bit)) == idle; };
        if (e.ps + u64((frameBits + 1.5) * bit) > endPs) break;    // 尚未收完,下次再處理
        if (sample(0.5)) continue;                         // 雜訊,不是起始位元
        UartByte b{e.ps, e.ps + u64((frameBits + 2) * bit), 0, false, false};
        int ones = 0;
        for (int k = 0; k < f.bits; k++) if (sample(1.5 + k)) { b.value |= u16(1 << k); ones++; }
        if (f.parity != 'N') b.parityError = ((ones + sample(1.5 + f.bits)) & 1) != (f.parity == 'O');
        b.framingError = !sample(frameBits + 1.5);
        busyUntil = e.ps + u64((frameBits + 1.5) * bit);
        out.push_back(b);
    }
}

// ---------------------------------------------------------------- I2C / SPI
void BusDecoder::feed(const std::array<const TraceChannel*, 4>& ch, u64 endPs) {
    if (cfg.proto == BusConfig::Can || cfg.proto == BusConfig::OneWire) { if (ch[0]) cfg.proto == BusConfig::Can ? can(*ch[0], endPs) : oneWire(*ch[0], endPs); return; }
    const int lines = cfg.proto == BusConfig::I2c ? 2 : cfg.proto == BusConfig::I2s ? 3 : 4;
    if (!init) { for (size_t i = 0; i < 4; i++) lv[i] = ch[i] && !ch[i]->edges.empty() ? ch[i]->edges[0].level : Level::Z; init = true; }
    for (;;) {
        // 依時間合併各線的邊緣;同一時刻先處理時脈拉低,再處理資料,最後才是時脈拉高
        int best = -1, rank = 0; u64 t = endPs;
        for (int i = 0; i < lines; i++) {
            const size_t k = size_t(i);
            if (!ch[k] || next[k] >= ch[k]->edges.size()) continue;
            const Edge& e = ch[k]->edges[next[k]];
            const bool clock = i == (cfg.proto == BusConfig::I2c ? 1 : 0);
            const int r = !clock ? 1 : e.level == Level::Low ? 0 : 2;
            if (e.ps < t || (best >= 0 && e.ps == t && r < rank)) { best = i; rank = r; t = e.ps; }
        }
        if (best < 0) return;
        const size_t k = size_t(best); const Level old = lv[k];
        lv[k] = ch[k]->edges[next[k]++].level;
        if (cfg.proto == BusConfig::I2c) i2c(best, old, t);
        else if (cfg.proto == BusConfig::I2s) i2s(best, old, t);
        else { if (!ch[1]) lv[1] = Level::Z; if (!ch[2]) lv[2] = Level::Z; if (!ch[3]) lv[3] = Level::Low; spi(best, old, t); }
    }
}
void BusDecoder::emit(BusEvent e, bool open) {
    if (!out.empty()) e.start = std::max(e.start, std::min(out.back().end, e.end));
    if (open || frames.empty()) frames.push_back({e.start, e.end, out.size(), 0});
    out.push_back(e); frames.back().count++; frames.back().end = e.end;
}
void BusDecoder::i2c(int line, Level was, u64 ps) {
    const bool sda = lv[0] != Level::Low, scl = lv[1] != Level::Low, old = was != Level::Low;       // 開汲極:沒有人拉低就是高電位
    if (line == 0) {
        if (!scl || sda == old) return;
        if (!sda) { emit({active ? BusEvent::Restart : BusEvent::Start, ps, ps}, true); active = address = true; }
        else if (active) { emit({BusEvent::Stop, ps, ps}, false); active = false; }
        n = 0; a = 0;
    } else if (scl && !old && active) {
        if (!n) first = ps;
        if (n < 8) { a = a << 1 | u32(sda); n++; return; }
        const u64 half = (ps - first) / 16;
        BusEvent e{address ? BusEvent::Address : BusEvent::Data, first - std::min(half, first), ps + half}; e.value = u16(a); e.nack = sda;
        emit(e, false); address = false; n = 0; a = 0;
    }
}
void BusDecoder::word(int bits) {
    const u64 half = bits > 1 ? (last - first) / u64(2 * (bits - 1)) : period / 2;
    BusEvent e{BusEvent::Data, first - std::min(half, first), last + half};
    auto order = [&](u32 v) { if (!cfg.lsbFirst) return v; u32 r = 0; for (int i = 0; i < bits; i++) if (v >> i & 1) r |= 1u << (bits - 1 - i); return r; };
    e.value = order(a); e.miso = order(b); e.hasMosi = drvA; e.hasMiso = drvB; e.bits = bits;
    const bool gap = lv[3] == Level::Low && !fresh && !out.empty() && !active && e.start > out.back().end + (e.end - e.start) * 2;
    emit(e, fresh || gap); fresh = false; n = 0; a = b = 0; drvA = drvB = false;
}
void BusDecoder::spi(int line, Level old, u64 ps) {
    if (line == 3) {                                     // active = 有接 CS,由 CS 決定分段
        active = true;
        if (lv[3] != Level::Low && old == Level::Low && n) word(n);
        n = 0; a = b = 0; drvA = drvB = false; fresh = true;
        return;
    }
    if (line || lv[3] != Level::Low || old == lv[0]) return;
    const bool rise = lv[0] == Level::High && old == Level::Low, fall = lv[0] == Level::Low && old == Level::High;
    if (!((cfg.mode == 0 || cfg.mode == 3) ? rise : fall)) return;
    if (n) {
        const u64 d = ps - last;
        if (period && d > 16 * period) { n = 0; a = b = 0; drvA = drvB = false; }        // 停頓過久:前面是雜訊或中途開始擷取
        else if (n >= 2 && last - first > 16 * d * u64(n - 1)) { n = 1; a &= 1; b &= 1; first = last; period = d; }   // 第一個邊緣是啟用 SPI 造成的
        else period = d;
    }
    if (!n) first = ps;
    last = ps; n++;
    a = a << 1 | u32(lv[1] == Level::High); b = b << 1 | u32(lv[2] == Level::High); drvA |= lv[1] != Level::Z; drvB |= lv[2] != Level::Z;
    if (n >= cfg.bits) word(n);
}

void BusDecoder::i2s(int line, Level old, u64 ps) {
    if (line || lv[0] != Level::High || old != Level::Low) return;                  // 上升緣取樣
    const bool w = lv[1] == Level::High, change = fresh ? false : w != ws;
    auto flush = [&] {
        const u64 half = n > 1 ? (last - first) / u64(2 * (n - 1)) : 0;
        BusEvent e{BusEvent::Data, first - std::min(half, first), last + half}; e.value = a; e.bits = n; e.miso = (ws != (cfg.mode == 1)) ? 1 : 0;
        emit(e, !e.miso); n = 0; a = 0; address = false;
    };
    auto push = [&] { if (!address) return; if (!n) first = ps; last = ps; a = a << 1 | u32(lv[2] == Level::High); if (++n >= cfg.bits) flush(); };       // address = 已對齊到字的開頭
    auto align = [&] { if (address && n) flush(); ws = w; address = true; n = 0; a = 0; };
    if (cfg.mode == 1) { if (change) align(); push(); }                               // WS 變化的同一個位元就是 MSB
    else { push(); if (change) align(); }                                             // 標準格式:WS 提早一個位元
    ws = w; fresh = false;
}
void BusDecoder::can(const TraceChannel& ch, u64 endPs) {
    if (cfg.baud <= 0) return;
    const double bit = 1e12 / cfg.baud; const auto& ed = ch.edges;
    for (size_t& i = next[0]; i < ed.size(); i++) {
        if (ed[i].level != Level::Low || ed[i].ps < busy || double(ed[i].ps - ed[i - 1].ps) < 9.5 * bit) continue;       // 訊框之前至少有 11 個隱性位元
        size_t j = i + 1; double ref = double(ed[i].ps), at = ref; int k = 0, run = 0; u32 crc = 0; bool prev = false, cut = false, stuff = false; Level cur = Level::Low;
        auto raw = [&] {                                                              // 每個下降緣重新同步,於 70% 處取樣
            at = ref + (k + 0.7) * bit;
            while (j < ed.size() && double(ed[j].ps) <= at) { cur = ed[j].level; if (cur == Level::Low) { ref = double(ed[j].ps); k = 0; at = ref + 0.7 * bit; } j++; }
            k++; cut |= at > double(endPs);
            return cur != Level::Low;
        };
        auto unstuff = [&] { if (run == 5) { const bool s = raw(); stuff |= s == prev; prev = s; run = 1; } };
        auto get = [&] { unstuff(); const bool b = raw(); run = b == prev ? run + 1 : 1; prev = b; crc = ((crc << 1) ^ (((crc >> 14 & 1) != u32(b)) ? 0x4599u : 0u)) & 0x7FFF; return b; };
        std::vector<BusEvent> ev;
        auto field = [&](int bits, BusEvent::Kind kind) { BusEvent e{kind, 0, 0}; for (int x = 0; x < bits && !cut && !stuff; x++) { const bool b = get(); if (!x) e.start = u64(at - 0.7 * bit); e.value = e.value << 1 | u32(b); } e.end = u64(at + 0.3 * bit); e.bits = bits; return e; };
        get();                                                                        // SOF
        BusEvent id = field(11, BusEvent::Id); bool rtr = get(); const bool ext = get(); bool fd;
        if (ext) { const BusEvent low = field(18, BusEvent::Id); id.value = id.value << 18 | low.value; id.end = low.end; id.bits = 29; rtr = get(); fd = get(); get(); } else fd = get();
        id.miso = rtr; ev.push_back(id);
        if (!fd) {
            BusEvent dlc = field(4, BusEvent::Dlc); ev.push_back(dlc);
            for (u32 x = 0; x < (rtr ? 0 : std::min(dlc.value, 8u)) && !cut && !stuff; x++) ev.push_back(field(8, BusEvent::Data));
            const u32 want = crc; BusEvent c = field(15, BusEvent::Crc); c.bad = c.value != want; ev.push_back(c);
            unstuff(); raw(); BusEvent ack{BusEvent::Ack, 0, 0}; ack.nack = raw(); ack.start = u64(at - 0.7 * bit); ack.end = u64(at + 0.3 * bit); ev.push_back(ack);
        }
        if (cut) return;                                                              // 尚未收完,下次再處理
        if (stuff || fd) { ev.assign(1, {BusEvent::Error, ed[i].ps, u64(at + 0.3 * bit)}); ev[0].value = stuff ? 1 : 2; ev[0].bad = true; }
        for (size_t x = 0; x < ev.size(); x++) emit(ev[x], !x);
        busy = u64(at);
    }
}
void BusDecoder::oneWire(const TraceChannel& ch, u64 endPs) {
    constexpr u64 us = 1'000'000; const auto& ed = ch.edges;
    for (size_t& i = next[0]; i < ed.size();) {
        if (ed[i].level != Level::Low) { i++; continue; }
        if (i + 1 >= ed.size()) return;
        const u64 fall = ed[i].ps, rise = ed[i + 1].ps, w = rise - fall;
        if (w >= 400 * us) {                                                          // 重置;之後 100 µs 內的低脈波是裝置回應
            BusEvent e{BusEvent::Reset, fall, rise}; e.nack = true; size_t to = i + 2;
            if (to < ed.size() ? ed[to].ps - rise <= 100 * us : endPs < rise + 150 * us) { if (to + 1 >= ed.size()) return; e.nack = false; e.end = ed[to + 1].ps; to += 2; }
            emit(e, true); active = address = true; n = 0; a = 0; i = to; continue;
        }
        if (active) {
            if (!n) first = fall;
            a |= u32(w < 15 * us) << n;
            if (++n == 8) { BusEvent e{address ? BusEvent::Command : BusEvent::Data, first, fall + std::max(w, 60 * us)}; e.value = a; emit(e, false); address = false; n = 0; a = 0; }
        }
        i += 2;
    }
}
double guessCanBaud(const TraceChannel& ch) {
    std::vector<u64> w; for (size_t i = std::max<size_t>(2, ch.edges.size() > 20000 ? ch.edges.size() - 20000 : 0); i < ch.edges.size(); i++) w.push_back(ch.edges[i].ps - ch.edges[i - 1].ps);
    if (w.size() < 10) return 0;
    std::nth_element(w.begin(), w.begin() + long(w.size() / 20), w.end()); const double f = 1e12 / double(w[w.size() / 20]); double best = 0;      // 5% 位置:避開雜訊
    for (double r : {10e3, 20e3, 33333., 50e3, 83333., 100e3, 125e3, 250e3, 500e3, 800e3, 1e6}) if (!best || std::abs(std::log(f / r)) < std::abs(std::log(f / best))) best = r;
    return best;
}

Measure measure(const TraceChannel& ch, u64 from, u64 to) {
    Measure m;
    u64 first = 0, last = 0, fall = 0, high = 0;
    const size_t begin = std::max<size_t>(1, size_t(std::lower_bound(ch.edges.begin(), ch.edges.end(), from, [](const Edge& e, u64 t) { return e.ps < t; }) - ch.edges.begin()));
    for (size_t i = begin; i < ch.edges.size() && ch.edges[i].ps <= to; i++) {
        const Edge& e = ch.edges[i];
        m.edges++;
        if (i > begin && ch.edges[i - 1].level != Level::Z) {
            const bool hi = ch.edges[i - 1].level == Level::High; const double w = double(e.ps - ch.edges[i - 1].ps) / 1e12; double &lo = hi ? m.minHigh : m.minLow, &up = hi ? m.maxHigh : m.maxLow;
            lo = lo ? std::min(lo, w) : w; up = std::max(up, w);
        }
        if (e.level == Level::High) {
            if (first) {
                const double p = double(e.ps - last) / 1e12;
                m.minPeriod = m.cycles ? std::min(m.minPeriod, p) : p;
                m.maxPeriod = std::max(m.maxPeriod, p);
                high += fall - last;
                m.cycles++;
            } else first = e.ps;
            last = e.ps;
        } else fall = e.ps;
    }
    if (m.cycles) { m.freq = double(m.cycles) * 1e12 / double(last - first); m.duty = double(high) / double(last - first); }
    return m;
}

void writeVcd(std::ostream& os, const std::vector<TraceChannel>& chs, u64 endPs) {
    os << "$timescale 1ps $end\n$scope module mcu $end\n";
    for (size_t i = 0; i < chs.size(); i++) os << "$var wire 1 " << char('!' + i) << ' ' << chs[i].name << " $end\n";
    os << "$upscope $end\n$enddefinitions $end\n";
    struct Ev { u64 ps; size_t ch; Level l; };
    std::vector<Ev> ev;
    for (size_t i = 0; i < chs.size(); i++) for (const Edge& e : chs[i].edges) ev.push_back({e.ps, i, e.level});
    std::stable_sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.ps < b.ps; });
    u64 t = ~0ull;
    for (const Ev& e : ev) {
        if (e.ps != t) os << '#' << (t = e.ps) << '\n';
        os << "01z"[int(e.l)] << char('!' + e.ch) << '\n';
    }
    if (t == ~0ull || t < endPs) os << '#' << endPs << '\n';
}
void writeCsv(std::ostream& os, const std::vector<TraceChannel>& chs) {
    os << "time_ps,channel,level\n";
    for (const auto& c : chs) for (const Edge& e : c.edges) os << e.ps << ',' << c.name << ',' << "01Z"[int(e.level)] << '\n';
}
