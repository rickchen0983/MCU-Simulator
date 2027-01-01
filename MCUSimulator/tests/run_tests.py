"""C++ 核心測試。用法:python MCUSimulator/tests/run_tests.py [mcusim 路徑]
前提:已執行 tools/build.py(韌體)並建置 MCUSimulator。速度測試的 bench.elf 會自動編譯。
1. 與網頁版核心執行相同週期數後,逐項比較暫存器、週期、指令數與整塊 SRAM。
2. 邏輯分析儀:由 Python 獨立解析 VCD,核對 UART、PWM、GPIO 波形。"""
import base64, re, subprocess, sys, tempfile
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / 'build'
EXE = str(Path(sys.argv[1]).resolve()) if len(sys.argv) > 1 else str(FW / 'qt/mcusim.exe')
sys.stdout.reconfigure(encoding='utf-8')
fails = []


def check(name, ok, detail=''):
    print(('  ok   ' if ok else '  FAIL ') + name + ('' if ok else f'  → {detail}'))
    if not ok:
        fails.append(name)


def sim(fw, *args):
    r = subprocess.run([EXE, str(FW / fw), *args], capture_output=True, timeout=60)
    return r.returncode, r.stdout.decode('utf-8', 'replace'), r.stderr.decode('utf-8', 'replace')


JS = '''([d, n]) => { const m = new Machine(), u = Uint8Array.from(atob(d), c => c.charCodeAt(0)); m.load(Loader.load(u.buffer, 'a.elf').segments);
  let out = ''; m.hooks.uart = (p, b) => out += String.fromCharCode(b); m.hooks.semihost = b => out += String.fromCharCode(...b);
  m.run(n); let h = 2166136261; for (const b of m.sram[1]) h = Math.imul(h ^ b, 16777619) >>> 0;
  return { out, state: `instrs=${m.cpu.instrs} cycles=${m.cycles} sram=${hex8(h)} xpsr=${hex8(m.cpu.xpsr)} regs=${[...m.cpu.r].map(hex8).join()}` }; }'''


def test_equivalence():
    print('與網頁版核心逐項比對')
    jobs = [('algo-O0.elf', 300_000_000), ('algo-Os.elf', 300_000_000), ('algo-O3.elf', 300_000_000), ('periph.elf', 5_000_000)]
    jobs += [('demo.elf', n) for n in (1000, 12_345, 1_000_003, 24_000_000, 96_000_001)]
    with sync_playwright() as p:
        b = p.chromium.launch(channel='msedge')
        pg = b.new_page()
        for f in ('cpu', 'disasm', 'loader', 'periph', 'machine'):
            pg.add_script_tag(path=str(ROOT / f'js/{f}.js'))
        js = [pg.evaluate(JS, [base64.b64encode((FW / f).read_bytes()).decode(), n]) for f, n in jobs]
        b.close()
    with ThreadPoolExecutor(4) as ex:
        nat = list(ex.map(lambda j: sim(j[0], '--cycles', str(j[1]), '--state'), jobs))
    for (f, n), a, (_, out, err) in zip(jobs, js, nat):
        st = re.search(r'instrs=.*?regs=\S+', err)
        check(f'{f} @ {n:,} 週期', bool(st) and st[0] == a['state'] and out == a['out'], f'\n    js  {a["state"]}\n    cpp {st and st[0]}')


def test_faults():
    print('錯誤情境與輸入檢查')
    rc, _, err = sim('demo.elf', '--uart', 'USART2=x@50ms', '--time', '200ms')
    check('UART 指令觸發 HardFault,指出位置與原因', rc == 3 and '無效位址 0x60000000' in err and 'command+' in err, err)
    for args in (['--probe', 'PZ9'], ['--probe', 'PE1'], ['--time', '5'], ['--pin', 'PA1=7@1ms'], ['--bogus'], ['--decode', 'PA2:9600:zzz']):
        rc, _, err = sim('demo.elf', *args)
        check(f'拒絕 {" ".join(args)}', rc == 2 and '錯誤' in err, (rc, err))


def parse_vcd(path):
    names, sig, t = {}, defaultdict(list), 0
    for ln in Path(path).read_text().splitlines():
        if ln.startswith('$var'):
            f = ln.split(); names[f[3]] = f[4]
        elif ln.startswith('#'):
            assert int(ln[1:]) >= t, 'VCD 時間倒退'
            t = int(ln[1:])
        elif ln and ln[0] in '01z' and ln[1:] in names:
            sig[names[ln[1:]]].append((t, ln[0]))
    return sig, t


def level(s, t):
    v = 'z'
    for a, b in s:
        if a > t:
            break
        v = b
    return v


def uart(s, bit, n=8):
    out, busy = [], 0
    for (a, x), (t, y) in zip(s, s[1:]):
        if x == '1' and y == '0' and t >= busy:
            near = [e for e in s if t - 1 <= e[0] <= t + 12 * bit]
            bits = [level(near, t + bit * (k + 1.5)) for k in range(n + 1)]
            out.append((sum((b == '1') << k for k, b in enumerate(bits[:n])), bits[n]))
            busy = t + bit * (n + 1.5)
    return out


def test_analyzer():
    print('邏輯分析儀')
    with tempfile.TemporaryDirectory() as d:
        vcd = f'{d}/a.vcd'
        rc, out, err = sim('demo.elf', '--probe', 'PA2,PA3,PA5,PA6,PC13', '--uart', 'USART2=t@50ms', '--pin', 'PC13=0@700ms', '--pin', 'PC13=1@750ms', '--time', '1500ms', '--vcd', vcd)
        s, end = parse_vcd(vcd)
        bit = 1e12 / (48e6 / 416)
        got = uart(s['PA2'], bit)
        check('PA2 波形解碼 = 韌體實際送出的文字', bytes(x for x, _ in got).decode() == out and 'uptime' in out, (bytes(x for x, _ in got), out))
        check('停止位元全部正確', all(b == '1' for _, b in got))
        check('PA3 波形為終端機送入的 "t"', uart(s['PA3'], bit) == [(ord('t'), '1')], s['PA3'])
        tx = s['PA2'][next(i for i, e in enumerate(s['PA2']) if e[1] == '0'):]      # 由第一個起始位元開始
        ivals = [b[0] - a[0] for a, b in zip(tx, tx[1:])]
        check(f'最短位元 {min(ivals) / 1e6:.3f} us ≈ 8.667 us', abs(min(ivals) - bit) < 1e5)
        led = [t for t, v in s['PA5'] if t and v in '01']
        gaps = [round((b - a) / 1e9) for a, b in zip(led, led[1:])]
        check(f'PA5 翻轉間隔 {gaps} ms:按鍵後由 500 變 100', 500 in gaps and gaps[-3:] == [100] * 3, gaps)
        check('PC13 按鍵波形', [(round(t / 1e9), v) for t, v in s['PC13']][-2:] == [(700, '0'), (750, '1')], s['PC13'])
        pwm = [(t, v) for t, v in s['PA6'] if t > 5e9]
        rises = [t for t, v in pwm if v == '1']
        per = {b - a for a, b in zip(rises, rises[1:])}
        check('PWM 週期為 1 ms 的整數倍(duty 0% / 100% 時沒有邊緣)', all(abs(x / 1e9 - round(x / 1e9)) < 1e-9 for x in per) and 10 ** 9 in per, sorted(per)[:5])
        highs = sorted({round((b[0] - a[0]) / 1e6) for a, b in zip(pwm, pwm[1:]) if a[1] == '1' and b[0] - a[0] < 1e9})
        check('PWM 高電位寬度為韌體設定的 10~990 us', highs == list(range(10, 1000, 10)), highs)
        # 擷取波形不得影響程式執行
        a = re.search(r'instrs=.*?regs=\S+', sim('demo.elf', '--cycles', '9000000', '--state')[2])[0]
        b = re.search(r'instrs=.*?regs=\S+', sim('demo.elf', '--cycles', '9000000', '--state', '--probe', 'PA2,PA5,PA6')[2])[0]
        check('接上探針不影響執行結果', a == b, (a, b))
        rc, _, err = sim('periph.elf', '--decode', 'PA9:9600', '--time', '1s')
        check('USART1 @9600 由 PA9 解碼出 "OK"', re.search(r'PA9 UART\] 2 bytes,錯誤 0:\s+OK', err), err)


def main():
    sys.path.insert(0, str(ROOT / 'tools'))
    import build
    build.build(build.find_gcc(), 'bench', [ROOT / 'MCUSimulator/tests/bench.c'], '-O2')
    test_equivalence(); test_faults(); test_analyzer()
    best = max((int(re.search(r'(\d+) MIPS', sim('bench.elf', '--time', '300s', '--state')[2])[1]) for _ in range(3)))
    print(f'\n速度(bench):{best} MIPS')
    print('全部通過' if not fails else f'失敗 {len(fails)} 項:' + ', '.join(fails))
    sys.exit(bool(fails))


if __name__ == '__main__':
    main()
