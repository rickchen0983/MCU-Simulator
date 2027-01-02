#include "simulator.h"
#include "stm32big.h"
#include <chrono>
using Clock = std::chrono::steady_clock;

void Simulator::attach() {
    m->onUart = [this](const std::string&, u8 b) { uart.append(char(b)); };
    m->onSemihost = [this](const std::string& s) { uart.append(s.data(), qsizetype(s.size())); };
    if (auto* f = dynamic_cast<Stm32f746*>(m.get()); f && card) f->insertCard(card);
}
void Simulator::setBoard(const std::string& id) {
    if (id == boardId) return;
    auto next = createMachine(id);
    if (running) setRunning(false);
    with([&](Machine&) {
        wiring[boardId] = probes;                                   // 每塊板子各自記住自己的接線
        m.swap(next); boardId = id; attach(); uart.clear(); image = {}; rebase = true;
        probes = wiring[id];                                        // 第一次使用的板子沒有接線
        for (const auto& pr : probes) if (pr.pin) m->probe(pr.pin->port, pr.pin->pin);
    });
    hasFirmware = false;
    emit boardChanged(); emit probesChanged();
}
Simulator::Simulator(QObject* parent) : QObject(parent), m(createMachine("nucleo-f030")), boardId("nucleo-f030") {
    attach();
    worker = std::thread([this] { loop(); });
}
Simulator::~Simulator() {
    { std::lock_guard l(mtx); quit = true; running = false; }
    cv.notify_all();
    worker.join();
}
QColor Simulator::color(int ch) {
    static const char* c[] = {"#e0594b", "#e08a1e", "#b59a00", "#3f9e4d", "#1a9aa8", "#3f7fe0", "#8a62d6", "#d0579f"};
    return QColor(QLatin1String(c[ch % 8]));
}

void Simulator::loop() {
    std::unique_lock l(mtx);
    Clock::time_point t0; u64 ps0 = 0; bool cont = false;
    while (!quit) {
        if (!running) { cont = false; cv.wait(l); rebase = true; continue; }
        const auto begin = Clock::now();
        if (rebase) { t0 = begin; ps0 = m->nowPs(); rebase = false; }
        const u64 goal = speed > 0 ? ps0 + u64(std::chrono::duration<double>(begin - t0).count() * speed * 1e12) : ~0ull;
        StopReason r;
        while (!r && m->nowPs() < goal && Clock::now() - begin < std::chrono::milliseconds(4)) {
            r = m->runUntilPs(std::min(goal, m->nowPs() + 200'000'000), cont);      // 每次最多 0.2 ms 模擬時間
            cont = true;
        }
        if (speed > 0 && m->nowPs() < goal && goal - m->nowPs() > u64(5e10 * speed)) rebase = true;   // 追不上即時速度:不累積落後
        if (r) {
            running = false; last = r;
            const QString text = describe(r); const bool err = r.kind == Stop::Fault || r.kind == Stop::Lockup;
            QMetaObject::invokeMethod(this, [this, text, err] { emit runningChanged(false); emit stopped(text, err); });
            continue;
        }
        l.unlock();
        while (waiters) std::this_thread::yield();
        if (speed > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        l.lock();
    }
}
QString Simulator::describe(const StopReason& r) const {
    QString s = QString::fromStdString(r.text);
    if ((r.kind == Stop::Fault || r.kind == Stop::Lockup) && m->cpu.lastFault.valid) {
        const std::string at = image.at(m->cpu.lastFault.pc);
        s += QStringLiteral(",發生於 %1").arg(at.empty() ? "0x" + QString::fromStdString(hex8(m->cpu.lastFault.pc)) : QString::fromStdString(at));
    }
    return s;
}
void Simulator::setRunning(bool r) {
    { waiters++; std::lock_guard l(mtx); waiters--; if (running == r) return; running = r; }
    cv.notify_all();
    emit runningChanged(r);
}
void Simulator::start() { if (hasFirmware) { with([&](Machine&) { last = {}; }); setRunning(true); } }
void Simulator::halt() { if (running) { setRunning(false); emit stopped({}, false); } }
void Simulator::setDebugged(bool on) { halt(); dbg = on; with([&](Machine& x) { x.breakpoints.clear(); x.watchpoints.clear(); last = {}; }); }
void Simulator::debugStep(u32 n) {
    halt();
    with([&](Machine& x) { last = {}; for (u32 i = 0; i < n && !last; i++) { last = x.debugStep(); if (!last && i + 1 < n && x.breakpoints.count(x.cpu.r[15])) break; } });
    emit stopped(describe(last), last.kind == Stop::Fault || last.kind == Stop::Lockup);
}
void Simulator::pause() { if (running) { setRunning(false); emit stopped({}, false); } }
void Simulator::step() {
    if (running || !hasFirmware) return;
    StopReason r; QString text;
    with([&](Machine& x) { r = x.stepOne(); text = describe(r); });
    emit stopped(text, r.kind == Stop::Fault || r.kind == Stop::Lockup);
}
void Simulator::reset() {
    with([&](Machine& x) { x.reset(); for (Usart* u : x.usarts) u->rxq.clear(); uart.clear(); rebase = true; });
    emit wasReset();
}
void Simulator::setSpeed(double s) { with([&](Machine&) { speed = s; rebase = true; }); }
std::string Simulator::load(const QByteArray& d, const QString& name, bool keepBoard) {
    Image img = loadImage({d.begin(), d.end()}, name.toStdString());
    std::string want = guessBoard(img); if (want == boardId) want.clear();
    if (!want.empty() && !keepBoard) setBoard(want);
    if (running) setRunning(false);
    with([&](Machine& x) { x.load(img.segments); image = std::move(img); uart.clear(); });
    hasFirmware = true;
    emit firmwareChanged();
    return want;
}
void Simulator::insertCard(std::shared_ptr<SdCard> c) { with([&](Machine& x) { card = std::move(c); if (auto* f = dynamic_cast<Stm32f746*>(&x)) f->insertCard(card); }); }
QByteArray Simulator::takeUart() { return with([&](Machine&) { return std::exchange(uart, {}); }); }

int Simulator::channelOf(PinId p) const { for (int i = 0; i < Channels; i++) if (probes[size_t(i)].pin == p) return i; return -1; }
int Simulator::freeChannel() const { for (int i = 0; i < Channels; i++) if (!probes[size_t(i)].pin) return i; return -1; }
void Simulator::connectProbe(int ch, PinId p) {
    if (ch < 0 || ch >= Channels || channelOf(p) == ch) return;
    if (const int old = channelOf(p); old >= 0) disconnectProbe(old);      // 同一腳位只接一個通道
    disconnectProbe(ch);
    with([&](Machine& x) { x.probe(p.port, p.pin); });
    probes[size_t(ch)] = {p, Probe::Auto, {}};
    emit probesChanged();
}
void Simulator::disconnectProbe(int ch) {
    auto& pr = probes[size_t(ch)];
    if (!pr.pin) return;
    with([&](Machine& x) { x.unprobe(pr.pin->port, pr.pin->pin); });
    pr = {};
    emit probesChanged();
}
