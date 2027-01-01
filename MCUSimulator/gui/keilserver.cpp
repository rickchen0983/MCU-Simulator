#include "keilserver.h"
#include "../keil/protocol.h"
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
using namespace keil;

namespace {
template <class T> QByteArray bytes(const T& v) { return {reinterpret_cast<const char*>(&v), qsizetype(sizeof v)}; }
std::string boardFor(const QByteArray& device) {
    const QByteArray d = device.toUpper();
    if (d.startsWith("STM32F030")) return "nucleo-f030";
    if (d.startsWith("STM32L476")) return "l476g-disco";
    if (d.startsWith("STM32F746")) return "f746g-disco";
    throw std::runtime_error("模擬器不支援專案選用的晶片 " + device.toStdString() + "。支援:STM32F030、STM32L476、STM32F746");
}
}

KeilServer::KeilServer(Simulator& s, QObject* parent) : QObject(parent), sim(s) {
    server.setSocketOptions(QLocalServer::UserAccessOption);        // 只允許同一位使用者連線
    connect(&server, &QLocalServer::newConnection, this, &KeilServer::accept);
    const QString name = qEnvironmentVariable("MCUSIM_PIPE", PipeName);     // 介面測試改用別的名稱,避免 Keil 連進來
    QLocalSocket other; other.connectToServer(name);            // 已有另一個模擬器視窗在服務時,不重複監聽
    if (!other.waitForConnected(50)) server.listen(name);
}
void KeilServer::accept() {
    while (QLocalSocket* s = server.nextPendingConnection()) {
        if (client && client->state() != QLocalSocket::ConnectedState) dropped();
        if (client) { s->abort(); s->deleteLater(); continue; }
        client = s; in.clear();
        connect(s, &QLocalSocket::readyRead, this, &KeilServer::receive);
        connect(s, &QLocalSocket::disconnected, this, &KeilServer::dropped);
        receive();
    }
}
void KeilServer::dropped() {
    if (!client) return;
    client->deleteLater(); client = nullptr;
    if (sim.debugged()) { sim.setDebugged(false); emit connectionChanged(false); }
}
void KeilServer::receive() {
    if (!client) return;
    in += client->readAll();
    while (client && in.size() >= qsizetype(sizeof(Request))) {
        Request q; std::memcpy(&q, in.constData(), sizeof q);
        if (q.magic != Magic || q.len > MaxData) { client->abort(); return; }
        if (in.size() < qsizetype(sizeof q + q.len)) return;
        const QByteArray data = in.mid(sizeof q, q.len); in.remove(0, qsizetype(sizeof q + q.len));
        Reply r{}; QByteArray out;
        try { out = handle(q.cmd, q.a, q.b, data); }
        catch (const std::exception& e) { r.error = 1; out = e.what(); }
        r.len = uint32_t(out.size());
        if (client) client->write(bytes(r) + out);
        if (client && q.cmd == Bye) { QLocalSocket* s = std::exchange(client, nullptr); s->disconnect(this); connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater); s->disconnectFromServer(); return; }   // 立刻讓出,Keil 燒錄後會馬上重新連線
        if (client) client->flush();                                // 對方已離開時,write 會觸發 dropped()
    }
}
QByteArray KeilServer::handle(uint32_t cmd, uint32_t a, uint32_t b, const QByteArray& data) {
    const u8* p = reinterpret_cast<const u8*>(data.constData()); const u32 n = u32(data.size());
    if (cmd != Hello && !sim.debugged()) throw std::runtime_error("尚未連線");
    switch (cmd) {
    case Hello:
        if (a != Version) throw std::runtime_error("驅動程式與模擬器的版本不同,請重新建置");
        sim.setBoard(boardFor(data));
        sim.setDebugged(true); emit connectionChanged(true);
        sim.halt(); sim.reset();
        return sim.with([](Machine& m) { return QByteArray::fromStdString(m.boardName); });
    case Read:
        if (b > MaxData) throw std::runtime_error("讀取長度過大");
        return sim.with([&](Machine& m) {
            QByteArray out; out.reserve(b);
            if (const u8* s = m.span(a, b)) { out.append(reinterpret_cast<const char*>(s), b); return out; }
            for (u32 i = 0; i < b;) {
                const u32 at = a + i, left = b - i; u32 v;
                const int size = !(at & 3) && left >= 4 ? 4 : !(at & 1) && left >= 2 ? 2 : 1;
                if (!m.peek(at, size, v)) throw std::runtime_error("無法讀取 0x" + hex8(at));
                out.append(reinterpret_cast<const char*>(&v), size); i += u32(size);
            }
            return out;
        });
    case Write: { u32 err = 0; if (!sim.with([&](Machine& m) { return m.debugWrite(a, p, n, err); })) throw std::runtime_error("無法寫入 0x" + hex8(err)); return {}; }
    case Program: sim.with([&](Machine& m) { m.patch(a, p, n, b & 1); }); sim.setLoaded(); return {};
    case GetRegs:
        return sim.with([](Machine& m) {
            Regs r{}; const Cpu& c = m.cpu;
            std::copy(c.r, c.r + 16, r.r); r.xpsr = c.xpsr(); r.msp = c.msp(); r.psp = c.psp(); r.control = c.control();
            r.primask = c.primask; r.basepri = c.basepri; r.faultmask = c.faultmask; r.hasFpu = c.v7; std::copy(c.s.begin(), c.s.end(), r.s); r.fpscr = c.fpscr;
            r.cycles = m.cycles; r.ps = m.nowPs();
            return bytes(r);
        });
    case SetReg:
        if (sim.isRunning()) throw std::runtime_error("執行中不能改暫存器");
        sim.with([&](Machine& m) { if (a >= 32 && a < 64) m.cpu.s[a - 32] = b; else if (a == 64) m.cpu.fpscr = b; else m.cpu.debugWrite(int(a), b); });
        return {};
    case Reset: sim.halt(); sim.reset(); return {};
    case Step: sim.debugStep(a); [[fallthrough]];
    case GetStatus: {
        Status s{}; std::string text;
        sim.with([&](Machine& m) {
            const StopReason& r = sim.lastStop();
            s.running = sim.isRunning(); s.pc = m.cpu.r[15]; s.watch = m.watchAddr; s.cycles = m.cycles; s.ps = m.nowPs();
            switch (r.kind) {
            case Stop::Break: s.why = Break; break; case Stop::Watch: s.why = Watch; break; case Stop::Fault: s.why = keil::Fault; break;
            case Stop::Lockup: s.why = Lockup; break; case Stop::Bkpt: s.why = Bkpt; break; case Stop::Exit: s.why = Exit; break;
            default: s.why = Paused;
            }
            text = sim.describe(r).toStdString();
        });
        return bytes(s) + QByteArray::fromStdString(text);
    }
    case Go: {
        if (n % sizeof(BreakSpec)) throw std::runtime_error("中斷點資料錯誤");
        std::vector<BreakSpec> list(n / sizeof(BreakSpec)); if (n) std::memcpy(list.data(), p, n);
        sim.halt();
        sim.with([&](Machine& m) {
            m.breakpoints.clear(); m.watchpoints.clear();
            if (a != 1) m.breakpoints.insert(a & ~1u);
            for (const auto& x : list)
                if (!x.type) m.breakpoints.insert(x.addr & ~1u);
                else m.watchpoints.push_back({x.addr, std::max(x.size, 1u), bool(x.type & 1), bool(x.type & 2)});
        });
        if (!sim.loaded()) throw std::runtime_error("模擬器中還沒有韌體");
        sim.start();
        return {};
    }
    case Halt: sim.halt(); return {};
    case SetBreak:
        sim.with([&](Machine& m) { if (b) m.breakpoints.insert(a & ~1u); else if (a == ~0u) m.breakpoints.clear(); else m.breakpoints.erase(a & ~1u); });
        return {};
    case Symbols: {
        QFile f(QString::fromUtf8(data));
        if (!f.open(QIODevice::ReadOnly)) return {};
        const QByteArray d = f.readAll();
        Image img = loadImage({d.begin(), d.end()}, QFileInfo(f).fileName().toStdString());
        sim.with([&](Machine&) { sim.image = std::move(img); });
        return {};
    }
    case Bye:
        sim.halt(); sim.setDebugged(false); emit connectionChanged(false);
        if (a) { sim.reset(); sim.start(); }
        return {};
    }
    throw std::runtime_error("不明的命令");
}
