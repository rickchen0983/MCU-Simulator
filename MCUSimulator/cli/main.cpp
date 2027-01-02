// 命令列模擬器:執行韌體、給予外部輸入、擷取腳位波形。
#include "stm32big.h"
#include "loader.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
extern "C" __declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned int);
#endif

static const char* kUsage = R"(用法:mcusim <韌體.elf|.hex|.bin> [選項]
  --board 名稱            nucleo-f030、l476g-disco、f746g-disco(省略時依韌體判斷)
  --time 500ms            模擬時間 (ns/us/ms/s),預設 1s
  --cycles N              改以 CPU 週期數指定長度
  --probe PA5,PA2         邏輯分析儀接上這些腳位
  --vcd 檔案 / --csv 檔案  輸出波形(VCD 可用 PulseView、GTKWave 開啟)
  --decode PA2:115200     解碼 UART,可加格式如 PA2:9600:8E1(會自動接上探針)
  --pin PC13=0@100ms      在指定時間設定外部電位 (0 / 1 / z)
  --uart USART2=文字@1ms  在指定時間由序列埠送入文字(支援 \r \n)
  --touch 120,80@1s       觸控螢幕按下的座標,off 表示放開(F746)
  --shot 檔案.bmp         結束時儲存螢幕畫面(F746)
  --sd 資料夾或映像檔     插入 microSD 卡,內容為資料夾的檔案或整張卡的 .img(F746)
                          加上 @時間 表示在該時間插入,--sd off@1s 為退卡
  --sd-save 檔案.img      結束時將卡片內容(含韌體寫入的資料)存成映像檔
  --adc 0=1.65            設定類比輸入電壓(通道編號或腳位,如 PA0=1.65)
  --dump 符號[:字數]      結束時印出變數內容
  --no-halt-on-fault      HardFault 時繼續執行韌體的處理函式
  --state                 結束時印出 CPU 狀態
)";

static u64 parseTime(const std::string& s) {
    size_t n; const double v = std::stod(s, &n); const std::string u = s.substr(n);
    const double k = u == "ns" ? 1e3 : u == "us" ? 1e6 : u == "ms" ? 1e9 : u == "s" ? 1e12 : 0;
    if (k == 0 || v < 0) throw std::runtime_error("時間格式錯誤:" + s);
    return u64(v * k + 0.5);
}
/// 14 段字型 → 字元(ST BSP 的字型;小數點與冒號另外附加)
static std::string glassText(u16 v) {
    static const u16 cap[] = {0xFE00, 0x6714, 0x1D00, 0x4714, 0x9D00, 0x9C00, 0x3F00, 0xFA00, 0x0014, 0x5300, 0x9841, 0x1900, 0x5A48, 0x5A09, 0x5F00, 0xFC00, 0x5F01, 0xFC01, 0xAF00, 0x0414, 0x5B00, 0x18C0, 0x5A81, 0x00C9, 0x0058, 0x05C0};
    static const u16 num[] = {0x5F00, 0x4200, 0xF500, 0x6700, 0xEA00, 0xAF00, 0xBF00, 0x4600, 0xFF00, 0xEF00};
    const u16 g = v & ~0x22; std::string s = "?";
    if (!g) s = " "; else if (g == 0xA000) s = "-";
    for (int i = 0; i < 10; i++) if (num[i] == g) s = char('0' + i);
    for (int i = 0; i < 26; i++) if (cap[i] == g) s = char('A' + i);
    return s + (v & 2 ? "." : "") + (v & 0x20 ? ":" : "");
}
static std::vector<std::string> split(const std::string& s, char c) { std::vector<std::string> o; std::stringstream ss(s); for (std::string x; std::getline(ss, x, c);) o.push_back(x); return o; }

static int run(int argc, char** argv) {
    struct Event { u64 ps; std::function<void()> fn; };
    std::vector<Event> events;
    struct Decode { int port, pin; UartFormat f; };
    std::vector<Decode> decodes;
    std::vector<std::string> dumps;
    std::string file, vcd, csv, shot, sdSave; std::shared_ptr<SdCard> card;
    u64 duration = 1'000'000'000'000, cyc = 0; bool state = false;
    std::string board;
    for (int i = 1; i < argc; i++) {                                // 其他選項要依開發板檢查,所以先決定開發板
        const std::string a = argv[i];
        if (a == "--board" && i + 1 < argc) board = argv[++i];
        else if (a == "--state" || a == "--no-skip" || a == "--no-halt-on-fault") continue;
        else if (a[0] == '-') i++;
        else file = a;
    }
    if (file.empty()) { std::cerr << kUsage; return 2; }
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("無法開啟 " + file);
    const Image img = loadImage({std::istreambuf_iterator<char>(in), {}}, file);
    const std::string guess = guessBoard(img);
    if (board.empty()) board = guess.empty() ? "nucleo-f030" : guess;
    const auto machine = createMachine(board);
    Machine& m = *machine;
    if (!guess.empty() && guess != m.boardId) std::cerr << "[注意] 這個韌體看起來是給 " << guess << " 的,目前模擬的是 " << m.boardId << '\n';
    auto* f746 = dynamic_cast<Stm32f746*>(&m); auto* l476 = dynamic_cast<Stm32l476*>(&m);

    auto pin = [&](const std::string& s, int& p, int& n) {
        if (!Machine::parsePin(s, p, n) || size_t(p) >= m.gpio.size() || !m.gpio[size_t(p)]) throw std::runtime_error("沒有這個腳位:" + s);
    };
    auto at = [](const std::string& s, std::string& head) { const size_t k = s.rfind('@'); head = s.substr(0, k); return k == std::string::npos ? 0 : parseTime(s.substr(k + 1)); };
    auto eq = [](const std::string& s) { const size_t k = s.find('='); if (k == std::string::npos) throw std::runtime_error("缺少 '=':" + s); return std::pair{s.substr(0, k), s.substr(k + 1)}; };

    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto val = [&]() -> std::string { if (i + 1 >= argc) throw std::runtime_error(a + " 缺少參數"); return argv[++i]; };
        int p, n; std::string h;
        if (a == "--board") val();
        else if (a == "--time") duration = parseTime(val());
        else if (a == "--cycles") cyc = std::stoull(val());
        else if (a == "--probe") { for (const auto& s : split(val(), ',')) { pin(s, p, n); m.probe(p, n); } }
        else if (a == "--vcd") vcd = val();
        else if (a == "--csv") csv = val();
        else if (a == "--decode") {
            const auto f = split(val(), ':'); pin(f.at(0), p, n); UartFormat u;
            if (f.size() > 1) u.baud = std::stod(f[1]);
            if (f.size() > 2) { if (f[2].size() != 3 || f[2][0] < '5' || f[2][0] > '9' || std::string("NEO").find(f[2][1]) == std::string::npos) throw std::runtime_error("UART 格式錯誤:" + f[2]); u.bits = f[2][0] - '0'; u.parity = f[2][1]; }
            m.probe(p, n); decodes.push_back({p, n, u});
        } else if (a == "--pin") {
            const u64 t = at(val(), h); auto [k, v] = eq(h); pin(k, p, n);
            if (v != "0" && v != "1" && v != "z") throw std::runtime_error("電位必須是 0、1 或 z:" + h);
            const Level l = v == "0" ? Level::Low : v == "1" ? Level::High : Level::Z;
            events.push_back({t, [&m, p, n, l] { m.setPin(p, n, l); }});
        } else if (a == "--uart") {
            const u64 t = at(val(), h); auto [k, v] = eq(h); Usart* u = nullptr;
            for (Usart* x : m.usarts) if (x->name == k) u = x;
            if (!u) throw std::runtime_error("沒有這個序列埠:" + k);
            std::vector<u8> b;
            for (size_t j = 0; j < v.size(); j++) { if (v[j] == '\\' && j + 1 < v.size() && (v[j + 1] == 'r' || v[j + 1] == 'n')) b.push_back(v[++j] == 'r' ? '\r' : '\n'); else b.push_back(u8(v[j])); }
            events.push_back({t, [&m, u, b] { m.sendUart(*u, b); }});
        } else if (a == "--adc") { auto [k, v] = eq(val()); m.setAnalog(k, std::stod(v)); }
        else if (a == "--shot") { shot = val(); if (!f746) throw std::runtime_error("--shot 只適用於 f746g-disco"); }
        else if (a == "--touch") {
            if (!f746) throw std::runtime_error("--touch 只適用於 f746g-disco");
            const u64 t = at(val(), h); std::vector<Ft5336::Point> pts;
            if (h != "off") { const auto c = split(h, ','); if (c.size() != 2) throw std::runtime_error("座標格式錯誤:" + h); pts.push_back({std::stoi(c[0]), std::stoi(c[1])}); }
            events.push_back({t, [f746, pts] { f746->touch(pts); }});
        }
        else if (a == "--sd") {
            if (!f746) throw std::runtime_error("--sd 只適用於 f746g-disco");
            const std::string s = val(); const size_t k = s.rfind('@');
            const bool timed = k != std::string::npos && !std::filesystem::exists(s);
            const std::string what = timed ? s.substr(0, k) : s; const u64 t = timed ? parseTime(s.substr(k + 1)) : 0;
            const auto c = what == "off" ? nullptr : SdCard::open(what);
            if (c) card = c;
            if (t) events.push_back({t, [f746, c] { f746->insertCard(c); }}); else f746->insertCard(c);
        }
        else if (a == "--sd-save") sdSave = val();
        else if (a == "--dump") dumps.push_back(val());
        else if (a == "--no-halt-on-fault") m.haltOnFault = false;
        else if (a == "--state") state = true;
        else if (a == "--no-skip") m.cpu.spinSkip = false;              // 測試用:不快轉空轉迴圈
        else if (a[0] == '-') throw std::runtime_error("不認識的選項:" + a);
    }
    m.onUart = [&](const std::string&, u8 b) { std::cout.put(char(b)); };
    m.onSemihost = [&](const std::string& s) { std::cout << s; };
    m.load(img.segments);
    m.clearTrace();

    std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.ps < b.ps; });
    const auto t0 = std::chrono::steady_clock::now();
    StopReason r;
    for (const auto& e : events) { if (e.ps > duration || (r = m.runUntilPs(e.ps))) break; e.fn(); }
    if (!r) r = cyc ? m.run(cyc > m.cycles ? cyc - m.cycles : 0) : m.runUntilPs(duration);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::cout.flush();

    for (const auto& [k, l] : m.logs) std::cerr << (l.error ? "[錯誤] " : "[警告] ") << l.msg << (l.count > 1 ? "(共 " + std::to_string(l.count) + " 次)" : "") << '\n';
    if (r) std::cerr << "[停止] " << r.text << '\n';
    if (m.cpu.lastFault.valid) { const std::string s = img.at(m.cpu.lastFault.pc); if (!s.empty()) std::cerr << "[位置] " << s << '\n'; }

    const u64 endPs = m.nowPs();
    auto channel = [&](int p, int n) -> const TraceChannel& { for (const auto& c : m.trace) if (c.port == p && c.pin == n) return c; throw std::logic_error("channel"); };
    for (const auto& c : m.trace) {
        const Measure x = measure(c);
        std::fprintf(stderr, "[%s] %zu 個邊緣", c.name.c_str(), x.edges);
        if (x.cycles) std::fprintf(stderr, ",%.6g Hz,工作週期 %.2f%%,週期 %.6g~%.6g ms", x.freq, x.duty * 100, x.minPeriod * 1e3, x.maxPeriod * 1e3);
        const Level l = m.pinLevel(c.port, c.pin);
        std::fprintf(stderr, ",結束時為 %s\n", l == Level::High ? "1" : l == Level::Low ? "0" : "z");
    }
    for (const auto& d : decodes) {
        const auto& c = channel(d.port, d.pin);
        std::string s; size_t errs = 0;
        const auto bytes = decodeUart(c, d.f, endPs);
        for (const auto& b : bytes) { s += char(b.value); errs += b.framingError || b.parityError; }
        std::cerr << "[" << c.name << " UART] " << bytes.size() << " bytes,錯誤 " << errs << ":\n" << s << '\n';
    }
    auto save = [&](const std::string& f, auto fn) { if (f.empty()) return; std::ofstream o(f, std::ios::binary); fn(o); if (!o) throw std::runtime_error("無法寫入 " + f); };
    if (!sdSave.empty()) { if (!card) throw std::runtime_error("--sd-save 需要搭配 --sd"); card->save(sdSave); }
    save(vcd, [&](std::ostream& o) { writeVcd(o, m.trace, endPs); });
    save(csv, [&](std::ostream& o) { writeCsv(o, m.trace); });
    if (l476 && l476->lcd->on()) {
        std::cerr << "[LCD] \"";
        for (int i = 0; i < 6; i++) std::cerr << glassText(l476->lcd->digit(i));
        std::cerr << "\" 長條 " << l476->lcd->bars() << '\n';
    }
    save(shot, [&](std::ostream& o) {                               // 32 位元 BMP
        std::vector<u32> px; int w, hh; f746->screen(px, w, hh);
        const u32 head[] = {54u + u32(px.size()) * 4, 0, 54, 40, u32(w), u32(-hh), 1u | 32u << 16, 0, u32(px.size()) * 4, 2835, 2835, 0, 0};
        o.write("BM", 2); o.write(reinterpret_cast<const char*>(head), sizeof head); o.write(reinterpret_cast<const char*>(px.data()), std::streamsize(px.size() * 4));
    });
    for (const auto& d : dumps) {
        const auto f = split(d, ':'); const Symbol* s = img.find(f.at(0));
        if (!s) throw std::runtime_error("找不到符號 " + f[0]);
        std::cerr << "[" << f[0] << "]";
        const u32 cnt = f.size() > 1 ? u32(std::stoul(f[1])) : 1;
        for (u32 i = 0; i < cnt; i++) { u32 v = 0; m.peek(s->addr + i * 4, 4, v); std::cerr << ' ' << hex8(v); }
        std::cerr << '\n';
    }
    if (state) {
        u32 h = 2166136261u; for (u8 b : m.sram.data) h = (h ^ b) * 16777619u;
        std::cerr << "[狀態] instrs=" << m.cpu.instrs << " cycles=" << m.cycles << " sram=" << hex8(h) << " xpsr=" << hex8(m.cpu.xpsr()) << " regs=";
        for (int i = 0; i < 16; i++) std::cerr << hex8(m.cpu.r[i]) << (i < 15 ? "," : "");
        std::cerr << " resets=" << m.resets.size() << '\n';
        std::fprintf(stderr, "[速度] %.0f MIPS,%.2f 秒\n", double(m.cpu.instrs) / wall / 1e6, wall);
    }
    if (!r) return 0;
    if (r.kind == Stop::Exit) return m.exitCode;
    return r.kind == Stop::Fault || r.kind == Stop::Lockup ? 3 : 0;
}
int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
    _setmode(1, _O_BINARY);                                         // 韌體輸出的位元組原樣送出
#endif
    std::ios::sync_with_stdio(false);
    try { return run(argc, argv); } catch (const std::exception& e) { std::cerr << "錯誤:" << e.what() << '\n'; return 2; }
}
