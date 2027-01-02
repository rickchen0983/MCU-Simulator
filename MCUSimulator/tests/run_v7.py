"""Cortex-M4F / M7F 與 L476、F746 開發板測試。用法:python MCUSimulator/tests/run_v7.py
CPU:同一份 C 程式在主機與模擬器的輸出逐字比對;DSP/Thumb-2 指令與參考實作比對;例外與錯誤依架構手冊自我檢查。
周邊:示範韌體的波形由獨立的 VCD 解析核對;空轉快轉與逐指令執行的最終狀態必須相同。
ST 官方範例另見 st_examples.py。"""
import os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'MCUSimulator/tools'), str(ROOT / 'MCUSimulator/tests')]
from build_fw import CPU, OUT, build, demos  # noqa: E402

EXE = str(OUT / 'qt/mcusim.exe')
BOARD = {'l476': 'l476g-disco', 'f746': 'f746g-disco'}
T, N = ROOT / 'tests/firmware', ROOT / 'MCUSimulator/tests/fw'
fails = []


def check(name, ok, detail=''):
    print(('  ok   ' if ok else '  FAIL ') + name + ('' if ok else f'  → {detail}'), flush=True)
    if not ok:
        fails.append(name)


def sim(elf, *args):
    r = subprocess.run([EXE, str(elf), *args], capture_output=True, timeout=60)
    return r.returncode, r.stdout.decode('utf-8', 'replace'), r.stderr.decode('utf-8', 'replace')


def test_cpu():
    print('CPU 指令集')
    host = {}
    subprocess.run(['gcc', '-O1', '-w', '-ffp-contract=off', str(N / 'fp.c'), '-o', str(OUT / 'fp_host.exe'), '-lm'], check=True)
    subprocess.run(['gcc', '-O1', '-w', '-ffp-contract=off', str(T / 'algo.c'), '-o', str(OUT / 'algo_host.exe'), '-lm'], check=True)
    for k in ('algo', 'fp'):
        host[k] = subprocess.run([str(OUT / f'{k}_host.exe')], capture_output=True).stdout.decode().replace('\r', '')

    def go(j):
        c, k, o = j
        e = build(c, f'{k}-{c}{o}', [(T if k == 'algo' else N) / f'{k}.c', T / 'semi.c'], o, ['-ffp-contract=off', '-w', *(['-DL4'] if c == 'l476' else [])])
        return j, sim(e, '--time', '100s', *(['--no-halt-on-fault'] if k == 'sys' else []))
    with ThreadPoolExecutor(5) as ex:
        for (c, k, o), (rc, out, err) in ex.map(go, [(c, k, o) for c in CPU for k in ('algo', 'fp', 'dsp', 'sys') for o in ('-O0', '-Os', '-O3') if not (k == 'sys' and o == '-O0')]):
            ok = out == host[k] if k in host else ',0 項不符' in out
            check(f'{c} {k} {o}', rc == 0 and len(out) > 10 and ok, out[:600] + err[:400])


def test_sdmmc():
    print('SDMMC 暫存器的寫入間隔')
    for o in ('-Os', '-O3'):
        for ok in (False, True):
            e = build('f746', f'sdgap{int(ok)}{o}', [N / 'sdgap.c', T / 'semi.c'], o, ['-w', *(['-DGAP_OK'] if ok else [])])
            rc, out, err = sim(e, '--time', '1s')
            check(f'{o} {"間隔足夠:正常寫入且沒有警告" if ok else "太快:忽略第二次寫入並提出警告"}', rc == 0 and ',0 項不符' in out and all((f'寫入 {r} 的間隔太短' in err) != ok for r in ('DCTRL', 'CLKCR')), out + err)


def vcd(path):
    ids, t, ev = {}, 0, {}
    for w in Path(path).read_text().splitlines():
        if w.startswith('$var'):
            p = w.split(); ids[p[3]] = p[4]; ev[p[4]] = []
        elif w.startswith('#'):
            t = int(w[1:])
        elif w and w[0] in '01zx' and w[1:] in ids:
            ev[ids[w[1:]]].append((t, w[0]))
    scale = re.search(r'\$timescale\s*(\d+)\s*(\w+)', Path(path).read_text())
    k = int(scale[1]) * {'ps': 1e-12, 'ns': 1e-9}[scale[2]]
    return {n: [(a * k, b) for a, b in v] for n, v in ev.items()}


def at(sig, t):
    v = 'z'
    for a, b in sig:
        if a > t:
            break
        v = b
    return v


def edges(sig, want):
    return [t for (t, v), (_, p) in zip(sig[1:], sig) if v == want and p != v]


def uart(sig, baud):
    out, t, bit = bytearray(), 0, 1 / baud
    for f in edges(sig, '0'):
        if f < t:
            continue
        out.append(sum((at(sig, f + bit * (1.5 + i)) == '1') << i for i in range(8)))
        assert at(sig, f + bit * 9.5) == '1', '停止位元錯誤'
        t = f + bit * 9.5
    return out.decode('latin1')


def spi(cs, sck, d, lo, hi):
    """CS 為低的區間內,於 SCK 上升緣取樣"""
    b = [at(d, t) for t in edges(sck, '1') if lo <= t < hi and at(cs, t) == '0']
    return [int(''.join('1' if x == '1' else '0' for x in b[i:i + 8]), 2) for i in range(0, len(b) - 7, 8)]


def i2c(scl, sda, limit):
    """回傳每次傳輸的位元組(含 ACK 位元)"""
    out, cur, bits = [], None, []
    ev = sorted([(t, 'c', v) for t, v in scl] + [(t, 'd', v) for t, v in sda])
    c = d = '1'                                         # 開汲極:沒有人拉低就是高電位
    for t, k, v in ev:
        v = '0' if v == '0' else '1'
        if t > limit:
            break
        if k == 'd':
            if c == '1' and d == '1' and v == '0':
                if cur:
                    out.append(cur)
                cur, bits = [], []
            elif c == '1' and d == '0' and v == '1' and cur is not None:
                out.append(cur); cur = None
            d = v
        else:
            if v == '1' and c == '0' and cur is not None:
                bits.append(d)
                if len(bits) == 9:
                    cur.append((int(''.join(bits[:8]), 2), bits[8])); bits = []
            c = v
    return out


def test_demos():
    print('示範韌體與波形')
    l4, f7 = demos()
    v4, v7, shot = OUT / 'demo_l476.vcd', OUT / 'demo_f746.vcd', OUT / 'demo_f746.bmp'
    with ThreadPoolExecutor(2) as ex:
        a = ex.submit(sim, l4, '--time', '2600ms', '--probe', 'PB2,PE8,PD5,PD7,PD1,PD3,PD4', '--uart', 'USART2=HELLO\\r@1s', '--pin', 'PA3=1@700ms', '--vcd', str(v4))
        b = ex.submit(sim, f7, '--time', '1300ms', '--probe', 'PI1,PB4,PA9,PH7,PH8', '--adc', 'PA0=2.2', '--touch', '450,80@200ms', '--touch', '100,100@300ms', '--touch', '200,100@400ms', '--touch', 'off@500ms', '--vcd', str(v7), '--shot', str(shot))
        (rc, out, err), (rc7, out7, err7) = a.result(), b.result()
    w = vcd(v4)
    check('L476 沒有警告或錯誤,依韌體自動選擇開發板', rc == 0 and not re.search(r'\[(警告|錯誤|注意)', err), err)
    txt = uart(w['PD5'], 115200)
    check('L476 USART2 波形 = 韌體輸出', txt == out and 'WHO_AM_I=212' in txt and 'led=125' in txt, (txt[:200], out[:200]))
    r = edges(w['PB2'], '1')
    check('L476 PB2 閃爍,按上鍵後加快一倍', abs(r[0] - .25) < 2e-3 and abs(r[-1] - r[-2] - .25) < 2e-3, r)
    p = edges(w['PE8'], '1'); steady = [b - a for a, b in zip(p, p[1:]) if abs(b - a - 1e-3) < 1e-6]
    hi = [next(t for t in edges(w['PE8'], '0') if t > x) - x for x in p[300:900:100]]
    check('L476 TIM1 CH1N PWM 1 kHz,佔空比漸變', len(steady) > len(p) * .98 and max(hi) - min(hi) > 3e-4, (len(steady), len(p), hi))
    lo = w['PD7'][0][0]
    mo, mi = spi(w['PD7'], w['PD1'], w['PD4'], lo, .05), spi(w['PD7'], w['PD1'], w['PD3'], lo, .05)
    check('L476 SPI2 波形:讀 WHO_AM_I 0x8F → 0xD4', mo[:2] == [0x8F, 0] and mi[1] == 0xD4, (mo[:4], mi[:4]))
    f = edges(w['PD1'], '1'); check('L476 SPI2 時脈 5 MHz', abs(f[1] - f[0] - 200e-9) < 2e-9, f[1] - f[0])
    check('L476 玻璃 LCD 顯示收到的文字', bool(re.search(r'\[LCD\] "[HELO ]{6}"', err)), err)
    w = vcd(v7)
    check('F746 沒有錯誤,依韌體自動選擇開發板', rc7 == 0 and not re.search(r'\[(警告|錯誤|注意)', err7), err7)
    txt = uart(w['PA9'], 115200)
    check('F746 USART1 波形 = 韌體輸出', txt == out7 and 'TOUCH ID=81' in txt and 'adc=2730' in txt, (txt[:200], out7[:200]))
    p = edges(w['PI1'], '1'); check('F746 PI1 閃爍 2 Hz', abs(p[1] - p[0] - .5) < 1e-3, p)
    x = i2c(w['PH7'], w['PH8'], .06)
    check('F746 I2C3 波形:FT5336 位址 0x70、暫存器 0xA8 → 0x51', len(x) > 1 and x[0] == [(0x70, '0'), (0xA8, '0')] and x[1] == [(0x71, '0'), (0x51, '1')], x[:2])
    c = edges([(t, '0' if v == '0' else '1') for t, v in w['PH7']], '1'); check('F746 I2C3 約 100 kHz', 8e4 < 1 / (c[3] - c[2]) < 1.2e5, 1 / (c[3] - c[2]))
    d = shot.read_bytes()[54:]; px = lambda x, y: d[(y * 480 + x) * 4:][:3][::-1].hex()
    check('F746 觸控畫出紅線', [px(150, 100), px(150, 120), px(460, 80), px(240, 2)] == ['e53935', '101820', 'e53935', '1e88e5'], [px(150, 100), px(150, 120), px(460, 80), px(240, 2)])


def test_skip():
    print('空轉快轉與逐指令執行等價')
    jobs = [(f'demo_{c}.elf', t, a) for c, t, a in (('l476', '350ms', ['--uart', 'USART2=HELLO\\r@200ms', '--pin', 'PA3=1@100ms', '--probe', 'PB2,PE8,PD5,PD1']), ('f746', '350ms', ['--touch', '100,100@150ms', '--touch', '200,150@200ms', '--probe', 'PI1,PB4,PA9,PH7']))]
    jobs += [(str(p.relative_to(OUT)), '300ms', []) for p in sorted(OUT.glob('examples/*/fw.elf'))]
    st = lambda r: (r[0], r[1], re.search(r'instrs=.*', r[2])[0], re.findall(r'\[P.*', r[2]))
    with ThreadPoolExecutor(5) as ex:
        res = list(ex.map(lambda j: (st(sim(OUT / j[0], '--time', j[1], '--state', *j[2])), st(sim(OUT / j[0], '--time', j[1], '--state', '--no-skip', *j[2]))), jobs))
    bad = [j[0] for j, (a, b) in zip(jobs, res) if a != b]
    check(f'{len(jobs)} 個韌體的暫存器、週期、SRAM、波形相同', not bad, bad)


def test_board():
    print('開發板判斷與選項檢查')
    for f, want in (('demo.elf', ''), ('demo_l476.elf', ''), ('demo_f746.elf', '')):
        for b in ('nucleo-f030', 'l476g-disco', 'f746g-disco'):
            _, _, e = sim(OUT / f, '--time', '1us', '--board', b)
            own = {'demo.elf': 'nucleo-f030', 'demo_l476.elf': 'l476g-disco', 'demo_f746.elf': 'f746g-disco'}[f] == b
            check(f'{f} 在 {b}:{"不提示" if own else "提示不相符"}', ('[注意]' in e) != own, e)
    # BIN 沒有晶片資訊:堆疊位址落在另一塊板的範圍時,仍須依周邊位址判斷
    import struct
    for f, b, sp in (('demo_f746.elf', 'f746g-disco', 0x20010000), ('demo_l476.elf', 'l476g-disco', 0x20018000), ('demo_l476.elf', 'l476g-disco', 0x20000EC8)):
        d = (OUT / f).read_bytes(); ph, = struct.unpack_from('<I', d, 28); n, = struct.unpack_from('<H', d, 44); img = bytearray()
        for i in range(n):
            t, off, va, pa, fs = struct.unpack_from('<5I', d, ph + 32 * i)
            if t == 1 and fs and 0x08000000 <= pa < 0x08200000: o = pa - 0x08000000; img.extend(b'\xff' * (o + fs - len(img))); img[o:o + fs] = d[off:off + fs]
        struct.pack_into('<I', img, 0, sp); p = OUT / f'guess_{b}.bin'; p.write_bytes(img)
        for other in ('l476g-disco', 'f746g-disco'):
            _, _, e = sim(p, '--time', '1us', '--board', other); check(f'BIN 判斷 {b}(指定 {other})', ('看起來是給 ' + b in e) == (b != other) and ('看起來' in e) == (b != other))
    for a in (['--board', 'x'], ['--touch', '1,1@1ms'], ['--shot', 'x.bmp'], ['--adc', 'PZ0=1']):
        check('拒絕 ' + ' '.join(a), sim(OUT / 'demo_l476.elf', *a)[0] == 2)


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    test_cpu(); test_sdmmc(); test_demos(); test_skip(); test_board()
    print('全部通過' if not fails else f'失敗 {len(fails)} 項:' + '、'.join(fails))
    sys.exit(bool(fails))
