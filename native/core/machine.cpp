#include "machine.h"
#include "periph.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <cmath>
#include <utility>

Machine::Machine() = default;
Machine::~Machine() = default;

void Machine::addPeriph(std::unique_ptr<Periph> p, u32 base) {
    p->base = base; pages[base >> 10] = p.get();
    if (p->timed()) timed.push_back(p.get());
    if (p->hasIrq()) irqSources.push_back(p.get());
    periphs.push_back(std::move(p));
}
void Machine::addPages(Periph* p, u32 base, u32 size) { for (u32 a = base; a < base + size; a += 1024) pages[a >> 10] = p; }
Memory* Machine::addMemory(const std::string& name, u32 base, u32 size, u8 fill, bool writable, bool enabled) {
    extra.push_back(std::make_unique<Memory>());
    Memory* m = extra.back().get();
    m->init(base, size, fill); m->name = name; m->writable = writable; m->enabled = enabled;
    return m;
}
Periph* Machine::find(const std::string& n) const { for (const auto& p : periphs) if (p->name == n) return p.get(); return nullptr; }
void Machine::finish() { if (!low) low = &flash; for (Gpio* g : gpio) if (g) g->resolve(); reset(); }
u32 Machine::analog(int adc, int ch) {
    for (const auto& a : analogInputs) for (auto [x, c] : a.channels) if (x == adc && c == ch) {
        const Level e = gpio[size_t(a.port)]->ext[size_t(a.pin)];
        const double v = a.port == 0 && (a.pin == 4 || a.pin == 5) && dac[a.pin - 4] >= 0 ? dac[a.pin - 4] : e == Level::High ? vref : e == Level::Low ? 0 : a.volts;
        return u32(std::clamp(std::floor(v / vref * 4095 + 0.5), 0.0, 4095.0));
    }
    return 0;
}
void Machine::setAnalog(const std::string& n, double v) {
    int p, k;
    for (auto& a : analogInputs) if (a.name == n || a.name == "IN" + n || (parsePin(n, p, k) && a.port == p && a.pin == k)) { a.volts = v; return; }
    throw std::runtime_error("沒有這個類比輸入:" + n);
}

// ---------------------------------------------------------------- 重置與載入
void Machine::reset() {
    logs.clear(); resets.clear();
    cycles = syncedAt = baseCyc = basePs = 0;
    for (auto& c : trace) c.edges.clear();
    traceTruncated = false; traceGeneration++;
    warmReset(0);
}
void Machine::warmReset(int flagBit) {
    const u32 csr = rcc->reg(rcc->csrOff);
    syncedAt = cycles;
    for (auto& p : periphs) p->reset();
    for (auto& d : spiDevices) { d->selected = false; d->reset(); }
    for (auto& d : i2cDevices) d.dev->reset();
    boardReset();
    memoryChanged();
    if (flagBit) rcc->setResetFlag(flagBit, csr);
    irqLevel = {}; resetReq.on = false; stopReason = {};
    cpu.reset();
    settle();
}
void Machine::requestReset(const std::string& kind, int bit, const std::string& why) { if (!resetReq.on) { resetReq = {true, kind, why, bit}; limit = 0; } }
std::pair<Memory*, u32> Machine::place(u32 addr, u32 len) {
    const u32 a = flash.alias != ~0u && addr - flash.alias < flash.size() ? addr - flash.alias + flash.base : flash.alias == ~0u && addr < flash.size() ? addr + flash.base : addr;
    std::vector<Memory*> all{&flash, &sram};
    for (auto& x : extra) all.push_back(x.get());
    for (Memory* m : all) if (a >= m->base && u64(a) + len <= u64(m->base) + m->size()) return {m, a - m->base};
    throw std::runtime_error("區段 0x" + hex8(addr) + "(" + std::to_string(len) + " bytes)超出 " + chipName + " 的記憶體範圍,請確認韌體的目標晶片");
}
void Machine::patch(u32 addr, const u8* p, u32 len, bool erase) {
    if (!len) return;
    auto [m, off] = place(addr, len);
    if (erase && m == &flash) { const u32 b = off & ~(flashPage - 1), e = std::min((off + len + flashPage - 1) & ~(flashPage - 1), flash.size()); eraseFlash(flash.base + b, e - b); }
    std::copy(p, p + len, m->data.begin() + off);
    if (!m->code.empty()) std::fill(m->code.begin() + (off > 1 ? off / 2 - 1 : 0), m->code.begin() + (off + len + 1) / 2, Insn{});
    cpu.dirty = true;
}
bool Machine::debugWrite(u32 addr, const u8* p, u32 len, u32& err) {
    u32 off, done = 0;
    const auto watches = std::exchange(watchpoints, {}); const u32 npriv = std::exchange(cpu.npriv, 0);
    try {
        while (done < len) {
            const u32 a = err = addr + done, left = len - done;
            if (Memory* m = region(a, off)) { const u32 n = std::min(left, m->size() - off); patch(m->base + off, p + done, n); done += n; continue; }
            const int size = !(a & 3) && left >= 4 ? 4 : !(a & 1) && left >= 2 ? 2 : 1;
            write(a, size, loadLe(p + done, size)); done += u32(size);
        }
    } catch (const Fault&) {} catch (const std::exception&) {}
    watchpoints = watches; cpu.npriv = npriv; cpu.dirty = true;
    return done == len;
}
void Machine::load(const std::vector<Segment>& segs) {
    for (const auto& s : segs) place(s.addr, u32(s.data.size()));
    flash.init(flash.base, flash.size(), 0xFF); sram.init(sram.base, sram.size(), 0);
    for (auto& x : extra) x->init(x->base, x->size(), x->writable ? 0 : 0xFF);
    memoryChanged();
    for (const auto& s : segs) { auto [m, off] = place(s.addr, u32(s.data.size())); std::copy(s.data.begin(), s.data.end(), m->data.begin() + off); }
    reset();
}
void Machine::eraseFlash(u32 addr, u32 len) {
    const u32 o = addr - flash.base;
    if (o >= flash.size() || len > flash.size() - o) return;
    std::fill_n(flash.data.begin() + o, len, u8(0xFF));
    if (!flash.code.empty()) std::fill(flash.code.begin() + (o ? o / 2 - 1 : 0), flash.code.begin() + (o + len) / 2, Insn{});
}
void Machine::log(const std::string& key, const std::string& msg, bool error) {
    auto [it, fresh] = logs.try_emplace(key, LogEntry{error, msg, 0, 0, 0});
    it->second.count++;
    if (fresh) { it->second.ps = nowPs(); it->second.pc = cpu.r[15]; if (onLog) onLog(it->second); }
}

// ---------------------------------------------------------------- 匯流排
Memory* Machine::region(u32 a, u32& off) {
    for (Memory* m : {&sram, &flash, &sys}) if ((off = a - m->base) < m->size()) return m;
    for (auto& x : extra) if ((off = a - x->base) < x->size()) {
        if (x->enabled) return x.get();
        throw Fault{x->name + " 尚未初始化就存取 0x" + hex8(a), a};
    }
    if (flash.alias != ~0u && (off = a - flash.alias) < flash.size()) return &flash;
    if (flash.alias == ~0u && a < low->size()) { off = a; return low; }
    return nullptr;
}
const Insn& Machine::fetchSlow(u32 pc) {
    u32 off;
    Memory* mem = region(pc, off);
    if (!mem) throw Fault{"從無效位址 0x" + hex8(pc) + " 取指令", pc, cfsr::IBusErr};
    if (mem->code.empty()) mem->code.resize(mem->size() / 2 + 2);
    codeMem = mem; codeBase = pc - off; codeSize = mem->size(); mem->executed = true;
    Insn& slot = mem->code[off >> 1];
    if (!slot.op) {
        u16 a, b = 0;
        std::memcpy(&a, &mem->data[off], 2);
        if (a >> 11 > 0x1C) { if (off + 4 > mem->size()) throw Fault{"從無效位址 0x" + hex8(pc + 2) + " 取指令", pc + 2, cfsr::IBusErr}; std::memcpy(&b, &mem->data[off + 2], 2); }
        slot = Cpu::decode(a, b, cpu.v7);
    }
    return slot;
}
u32 Machine::readSlow(u32 a, int size) {
    if (a & u32(size - 1)) {
        if (!cpu.v7 || (cpu.ccr & 8) || a >> 29 == 2 || a >= 0xA0000000) throw Fault{"未對齊的 " + std::to_string(size * 8) + " 位元讀取 0x" + hex8(a), a, cfsr::Unaligned};
        u32 v = 0;
        for (int i = 0; i < size; i++) v |= read(a + u32(i), 1) << i * 8;
        return v;
    }
    if (!watchpoints.empty()) checkWatch(a, u32(size), false, 0);
    u32 off;
    if (Memory* m = region(a, off)) { touch(m, a, off); return loadLe(&m->data[off], size); }
    if (bitBand && (a & 0xDE000000) == 0x42000000) return read((a & 0xF0000000) + (a >> 5 & 0xFFFFF), 1) >> (a >> 2 & 7) & 1;
    if (bitBand && (a & 0xFE000000) == 0x22000000) return read(0x20000000 + (a >> 5 & 0xFFFFF), 1) >> (a >> 2 & 7) & 1;
    return readPeriph(a, size);
}
u32 Machine::readPeriph(u32 a, int size) {
    Periph* p = findPeriph(a, false);
    if (!p) { cpu.dirty = true; return 0; }
    if (!p->steady((a - p->base) & ~3u)) cpu.dirty = true;
    sync();
    accessSize = size;
    mark(p);
    const u32 w = p->read((a - p->base) & ~3u, false) >> (a & 3) * 8;
    pumpDma(); updateIrq(); reschedule();
    return size == 4 ? w : size == 2 ? w & 0xFFFF : w & 0xFF;
}
void Machine::writeSlow(u32 a, int size, u32 val) {
    if (a & u32(size - 1)) {
        if (!cpu.v7 || (cpu.ccr & 8) || a >> 29 == 2 || a >= 0xA0000000) throw Fault{"未對齊的 " + std::to_string(size * 8) + " 位元寫入 0x" + hex8(a), a, cfsr::Unaligned};
        for (int i = 0; i < size; i++) write(a + u32(i), 1, val >> i * 8 & 0xFF);
        return;
    }
    if (!watchpoints.empty()) checkWatch(a, u32(size), true, val);
    u32 off;
    Memory* mem = region(a, off);
    if (mem && mem != &flash && mem != &sys && mem->writable) { touch(mem, a, off); writeRam(*mem, off, size, val); return; }
    if (mem == &flash) { programFlash(a, off, size, val); return; }
    if (mem) throw Fault{"寫入唯讀的" + (mem->name.empty() ? std::string("系統記憶體") : mem->name) + " 0x" + hex8(a), a};
    if (bitBand && ((a & 0xFE000000) == 0x42000000 || (a & 0xFE000000) == 0x22000000)) {
        const u32 t = (a & 0xF0000000) + (a >> 5 & 0xFFFFC), bit = (a >> 2 & 31);
        const u32 o = read(t, 4);
        write(t, 4, val & 1 ? o | 1u << bit : o & ~(1u << bit));
        return;
    }
    cpu.dirty = true;
    Periph* p = findPeriph(a, true);
    if (!p) return;
    sync();
    accessSize = size;
    const u32 sh = (a & 3) * 8, mask = size == 4 ? ~0u : (size == 2 ? 0xFFFFu : 0xFFu) << sh;
    mark(p); if (p == rcc) markAll();
    p->write((a - p->base) & ~3u, val << sh, mask);
    pumpDma();
    if (tracing()) tracePins();
    updateIrq(); reschedule();
}
void Machine::programFlash(u32 a, u32 off, int size, u32 val) {
    flashCtl->program(a, off, size, val);
    mark(flashCtl);
    if (!flash.code.empty()) for (u32 i = (off & ~7u) / 2, n = i; i < n + 4; i++) { flash.code[i].op = 0; if (i) flash.code[i - 1].op = 0; }
    cpu.dirty = true;
}
Periph* Machine::findPeriph(u32 a, bool isWrite) {
    Periph* p = pageOf(a);
    if (!p) {
        if (a < 0x40000000 || a >= periphEnd || a >> 29 == 3 || a >> 29 == 4) throw Fault{std::string(isWrite ? "寫入" : "讀取") + "無效位址 0x" + hex8(a), a};
        log("res" + std::to_string(a >> 10), "存取不存在的周邊位址 0x" + hex8(a) + "(這顆晶片沒有此周邊)");
        return nullptr;
    }
    if (a >= 0xE0000000 && !cpu.privileged()) throw Fault{"非特權模式存取系統暫存器 0x" + hex8(a), a};
    if (!rcc->enabled(p->gate)) { log("clk" + p->name, p->name + " 的時脈尚未在 RCC 開啟就被存取:寫入無效、讀取為 0"); return nullptr; }
    return p;
}
const u8* Machine::span(u32 a, u32 len) {
    u32 off;
    try { if (Memory* m = region(a, off); m && u64(off) + len <= m->size()) return &m->data[off]; } catch (const Fault&) {}
    return nullptr;
}
Periph* Machine::pageOf(u32 a) {
    const u32 k = a >> 12 == 0xE000E ? 0xE000E000 >> 10 : a >> 10;
    if (k == lastPage) return lastPeriph;
    const auto it = pages.find(k);
    if (it == pages.end()) return nullptr;
    lastPage = k; lastPeriph = it->second;
    return lastPeriph;
}
u32 Machine::busRead(u32 a, int size) {
    a &= ~u32(size - 1);
    u32 off;
    if (Memory* m = region(a, off)) return loadLe(&m->data[off], size);
    Periph* p = pageOf(a);
    if (!p || a >= 0xE0000000) throw Fault{"DMA 讀取無效位址 0x" + hex8(a), a};
    if (!rcc->enabled(p->gate)) return 0;
    accessSize = size;
    mark(p);
    const u32 w = p->read((a - p->base) & ~3u, false) >> (a & 3) * 8;
    return size == 4 ? w : w & ((1u << size * 8) - 1);
}
void Machine::busWrite(u32 a, int size, u32 v) {
    a &= ~u32(size - 1);
    u32 off;
    if (Memory* m = region(a, off)) {
        if (m == &flash || !m->writable || m == &sys) throw Fault{"DMA 寫入唯讀位址 0x" + hex8(a), a};
        writeRam(*m, off, size, v);
        return;
    }
    Periph* p = pageOf(a);
    if (!p || a >= 0xE0000000) throw Fault{"DMA 寫入無效位址 0x" + hex8(a), a};
    if (!rcc->enabled(p->gate)) return;
    accessSize = size;
    const u32 sh = (a & 3) * 8, mask = size == 4 ? ~0u : (size == 2 ? 0xFFFFu : 0xFFu) << sh;
    mark(p);
    p->write((a - p->base) & ~3u, v << sh, mask);
}
void Machine::pumpDma() { for (Dma* d : dmas) if (d->active) d->pump(); }
bool Machine::peek(u32 a, int size, u32& out) {
    a &= ~u32(size - 1);
    u32 off;
    try { if (Memory* m = region(a, off)) { out = loadLe(&m->data[off], size); return true; } } catch (const Fault&) { return false; }
    Periph* p = pageOf(a);
    if (!p) return false;
    accessSize = size;
    out = p->read((a - p->base) & ~3u, true) >> (a & 3) * 8;
    if (size < 4) out &= (1u << size * 8) - 1;
    return true;
}
void Machine::checkWatch(u32 a, u32 size, bool w, u32 val) {
    for (const auto& p : watchpoints)
        if (a < p.addr + p.size && a + size > p.addr && (w ? p.onWrite : p.onRead))
            watchAddr = p.addr, stop(Stop::Watch, "監看點 0x" + hex8(p.addr) + (w ? ":寫入 0x" + hex8(val) : std::string(":讀取")) + "(PC 0x" + hex8(cpu.r[15]) + ")");
}

// ---------------------------------------------------------------- 時間與中斷
u64 Machine::psAt(u64 cyc) const {                                  // 以整數運算,長時間執行也不累積誤差
    const u64 n = cyc - baseCyc, q = n / hz, r = n % hz, ns = r * 1'000'000'000;
    return basePs + q * 1'000'000'000'000 + ns / hz * 1000 + ns % hz * 1000 / hz;
}
void Machine::clockChanged() {
    markAll();
    if (rcc->hclk != hz) { basePs = psAt(cycles); baseCyc = cycles; hz = rcc->hclk; }
    if (maxHz && rcc->sysclk > maxHz * 1.0001) log("oc", "SYSCLK 超過 " + chipName + " 的 " + std::to_string(maxHz / 1000000) + " MHz 上限");
    if (const u32 ws = flashCtl ? flashCtl->reg(0) & 15 : 0; zeroWaitHz && flashCtl && rcc->hclk > (ws + 1) * u64(zeroWaitHz) + 1000)
        log("ws", "HCLK " + std::to_string(rcc->hclk / 1000000) + " MHz 時 Flash 等待週期 (LATENCY) 只設為 " + std::to_string(ws) + ",真實硬體可能當機");
}
void Machine::sync() {
    const u64 n = cycles - syncedAt;
    if (!n) return;
    if (cycles >= deadline) cpu.dirty = true;                       // 事件可能改變周邊狀態,空轉迴圈須重新觀察一輪
    syncedAt = cycles;
    for (size_t i = 0; i < live.size(); i++) { mark(live[i]); live[i]->tick(n); }
    pumpDma();
}
void Machine::mark(Periph* p) { if (!p->marked) { p->marked = true; marks.push_back(p); } }
void Machine::markAll() { for (auto& p : periphs) mark(p.get()); }
void Machine::reschedule() {
    u64 d = ~0ull;
    for (Periph* p : live) d = std::min(d, p->next());
    deadline = d == ~0ull ? d : syncedAt + d;
    limit = std::min(limit, deadline);
}
/// 只有被標記的周邊(剛被存取、正在計時或由 DMA 觸及)需要重新計算
void Machine::updateIrq() {
    bool changed = false, relist = false;
    for (size_t i = 0; i < marks.size(); i++) {
        Periph* p = marks[i];
        p->marked = false;
        if (p->hasIrq()) { Irqs q; p->irq(q); if (q.w != p->lines.w) { p->lines = q; changed = true; } }
        if (p->timed()) if (const bool on = p->running(); on != p->live) { p->live = on; relist = true; }
    }
    marks.clear();
    if (relist) { live.clear(); for (Periph* p : timed) if (p->live) live.push_back(p); }
    const Irqs old = irqLevel;
    if (changed) { irqLevel = {}; for (Periph* p : irqSources) for (size_t w = 0; w < 4; w++) irqLevel.w[w] |= p->lines.w[w]; }
    const Irqs& now = irqLevel;
    for (int w = 0; w < 4; w++) {
        u32 lv = now.w[size_t(w)];
        for (int i = w * 32; lv; i++, lv >>= 1)
            if ((lv & 1) && (!(old.w[size_t(w)] >> (i & 31) & 1) || !cpu.active[16 + i])) cpu.setPending(16 + i);
    }
}
void Machine::settle() { sync(); markAll(); updateIrq(); reschedule(); if (tracing()) tracePins(); }
void Machine::peripheralReset(u32 reg, u32 val) { for (auto& p : periphs) if (p->gate.rstReg == int(reg) && (val >> p->gate.bit & 1)) { p->reset(); mark(p.get()); } }

// ---------------------------------------------------------------- 腳位與邏輯分析儀
bool Machine::parsePin(const std::string& s, int& port, int& pin) {
    if (s.size() < 3 || s.size() > 4 || (s[0] | 32) != 'p') return false;
    port = (s[1] | 32) - 'a'; pin = 0;
    for (size_t i = 2; i < s.size(); i++) { if (s[i] < '0' || s[i] > '9') return false; pin = pin * 10 + s[i] - '0'; }
    return port >= 0 && port < 11 && pin < 16;
}
const PinFunction* Machine::function(int port, int pin) const {
    return gpio[size_t(port)]->fn[size_t(pin)];
}
bool Machine::routed(const Periph* p, int signal) const {
    for (const auto& f : pinFunctions) if (f.periph == p && f.signal == signal && function(f.port, f.pin) == &f) return true;
    return false;
}
void Machine::pinEdges(int port, u32 changed, u32 now) {
    if (exti) { mark(exti); exti->edges(port, changed, now); }
    for (auto& d : spiDevices) if (d->csPort == port && (changed >> d->csPin & 1)) { d->selected = !(now >> d->csPin & 1); d->select(d->selected); }
}
Level Machine::pinLevel(int port, int pin) const { return gpio[size_t(port)]->level(pin); }
void Machine::setPin(int port, int pin, Level l) { sync(); gpio[size_t(port)]->ext[size_t(pin)] = l; gpio[size_t(port)]->recalc(); settle(); }
void Machine::sendUart(Usart& u, const std::vector<u8>& b) { sync(); u.rxq.insert(u.rxq.end(), b.begin(), b.end()); settle(); }
void Machine::probe(int port, int pin) {
    if (size_t(port) >= gpio.size() || !gpio[size_t(port)]) throw std::runtime_error(chipName + " 沒有 GPIO" + char('A' + port));
    for (const auto& c : trace) if (c.port == port && c.pin == pin) return;
    if (trace.size() >= 64) throw std::runtime_error("邏輯分析儀最多 64 個通道");
    sync();
    trace.push_back({port, pin, std::string("P") + char('A' + port) + std::to_string(pin), {}});
    trace.back().record(pinLevel(port, pin), nowPs());
}
void Machine::unprobe(int port, int pin) { std::erase_if(trace, [&](const TraceChannel& c) { return c.port == port && c.pin == pin; }); traceGeneration++; }
const TraceChannel* Machine::channel(int port, int pin) const { for (const auto& c : trace) if (c.port == port && c.pin == pin) return &c; return nullptr; }
void Machine::clearTrace() { sync(); traceTruncated = false; traceGeneration++; for (auto& c : trace) { c.edges.clear(); c.record(pinLevel(c.port, c.pin), nowPs()); } }
void Machine::tracePins() {
    if (traceTruncated) return;
    const u64 t = nowPs();
    for (auto& c : trace) c.record(pinLevel(c.port, c.pin), t);
}
void Machine::traceSignal(const Periph* p, int signal, Level l, u64 cyc) {
    if (traceTruncated) return;
    for (auto& c : trace) {
        const PinFunction* f = function(c.port, c.pin);
        if (!f || f->periph != p || f->signal != signal) continue;
        c.record(l == Level::Z ? pinLevel(c.port, c.pin) : l, psAt(cyc));
        if (c.edges.size() > traceLimit) { traceTruncated = true; log("trace", "邏輯分析儀記錄已滿,停止擷取"); }
    }
}

// ---------------------------------------------------------------- 除錯事件
void Machine::onHardFault(const FaultInfo& f, int n) {
    const std::string k = n == exc::MemManage ? "MemManage" : n == exc::BusFault ? "BusFault" : n == exc::UsageFault ? "UsageFault" : "HardFault";
    log("hf" + hex8(f.pc), k + ":" + f.reason + "(PC 0x" + hex8(f.pc) + ")", true);
    if (haltOnFault) stop(Stop::Fault, k + ":" + f.reason);
}
int Machine::onBkpt(u32 imm, u32) {
    if (imm != 0xAB) { stop(Stop::Bkpt, "執行到 BKPT #" + std::to_string(imm)); return 1; }
    u32* r = cpu.r; const u32 arg = r[1];
    auto word = [&](u32 a) { u32 v = 0; peek(a, 4, v); return v; };
    auto text = [&](u32 a, u32 max, bool z) { std::string s; u32 b; for (u32 i = 0; i < max && peek(a + i, 1, b) && !(z && !b); i++) s += char(b); return s; };
    auto out = [&](const std::string& s) { if (onSemihost) onSemihost(s); };
    switch (r[0]) {
    case 1: r[0] = 1; break;
    case 3: out(text(arg, 1, false)); break;
    case 4: out(text(arg, 4096, true)); break;
    case 5: out(text(word(arg + 4), std::min(65536u, word(arg + 8)), false)); r[0] = 0; break;
    case 0x18: case 0x20:
        exitCode = r[0] == 0x20 ? int(word(arg + 4)) : arg == 0x20026 ? 0 : 1;
        stop(Stop::Exit, "韌體以 semihosting 結束 (code " + std::to_string(exitCode) + ")");
        break;
    default: log("semi" + std::to_string(r[0]), "不支援的 semihosting 呼叫 " + std::to_string(r[0])); r[0] = ~0u;
    }
    return 1;
}

// ---------------------------------------------------------------- 執行
void Machine::poll() {
    if (cycles >= deadline) { sync(); updateIrq(); reschedule(); }
    if (resetReq.on) {
        const auto q = resetReq;
        log("rst" + std::to_string(cycles), "系統重置:" + q.why);
        warmReset(q.bit);
        resets.push_back(q.kind);
    }
    if (cpu.irqCheck) cycles += u64(cpu.service());
}
StopReason Machine::run(u64 budget, const std::function<bool(u32)>& until, bool cont) {
    const u64 end = cycles + budget;
    bool skip = !cont;                                              // 起始位址的中斷點不再觸發
    const u32 startPc = cpu.r[15];
    stopReason = {};
    cpu.dirty = true;                                               // 上次執行後,外界可能改變了輸入
    while (cycles < end) {
        poll();
        if (!cpu.lockup.empty()) { stop(Stop::Lockup, "CPU Lockup:" + cpu.lockup); break; }
        if (cpu.sleeping) { cycles = std::max(cycles + 1, std::min(deadline, end)); continue; }
        if (cpu.irqCheck || resetReq.on) { limit = 0; }
        else limit = std::min(deadline, end);
        const bool slow = until || !breakpoints.empty();
        if (!slow) { cpu.runFast(); skip = false; }                 // limit 由 attention()/stop() 歸零即離開
        else do {
            const u32 pc = cpu.r[15];
            if (!(skip && pc == startPc)) {
                if (breakpoints.count(pc)) { stop(Stop::Break, "中斷點 0x" + hex8(pc)); break; }
                if (until && until(pc)) { stop(Stop::Until, ""); break; }
            }
            skip = false;
            cycles += u64(cpu.step());
        } while (cycles < limit);
        if (stopReason) break;
    }
    settle();
    return stopReason;
}
StopReason Machine::runUntilPs(u64 ps, bool cont) {
    while (nowPs() < ps) {
        const double left = double(ps - nowPs()) * double(hz) / 1e12;
        if (StopReason r = run(u64(std::clamp(left + 1, 1.0, double(hz) / 1000)), nullptr, cont)) return r;
        cont = true;
    }
    return {};
}
StopReason Machine::debugStep() {
    cpu.maskIrq = true;
    for (int i = 0; i < 20000 && cpu.sleeping && deadline != ~0ull; i++) stepOne();      // WFI:等到會喚醒的事件
    StopReason r = stepOne();
    cpu.maskIrq = false; cpu.irqCheck = true;
    return r;
}
StopReason Machine::stepOne() {
    stopReason = {};
    poll();
    if (!cpu.lockup.empty()) stop(Stop::Lockup, "CPU Lockup:" + cpu.lockup);
    else if (cpu.sleeping) { if (deadline != ~0ull) { cycles = std::max(cycles, deadline); poll(); } }
    else cycles += u64(cpu.step());
    settle();
    return stopReason;
}
