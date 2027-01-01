"""模擬器自動測試。用法:python tests/run_tests.py [--no-build] [disasm alu algo periph fault demo svd]
需要 playwright(使用系統已安裝的 Edge)、arm-none-eabi-gcc 與主機 gcc。"""
import base64, glob, random, re, subprocess, sys, xml.etree.ElementTree as ET
from pathlib import Path
from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import build as fw

sys.stdout.reconfigure(encoding='utf-8')
OUT = ROOT / 'build'
fails = []


def check(name, ok, detail=''):
    print(('  ok   ' if ok else '  FAIL ') + name + ('' if ok else f'  → {detail}'))
    if not ok:
        fails.append(name)


def eq(name, got, want):
    check(name, got == want, f'得到 {got!r},應為 {want!r}')


HARNESS = '''
window.mk = (b64, name) => {
  const m = new Machine(), u = Uint8Array.from(atob(b64), c => c.charCodeAt(0));
  const img = Loader.load(u.buffer, name); m.load(img.segments);
  m.sym = Object.fromEntries(img.symbols.map(s => [s.name, s.addr]));
  m.semi = ''; m.uartOut = []; m.resets = [];
  m.hooks.semihost = b => { m.semi += String.fromCharCode(...b); };
  m.hooks.uart = (n, b) => m.uartOut.push([n, b, m.time]);
  m.hooks.reset = k => m.resets.push(k);
  m.text = () => String.fromCharCode(...m.uartOut.map(x => x[1]));
  m.warns = () => [...m.logs.values()].map(l => l.msg);
  return m;
};
'''


def b64(name):
    return base64.b64encode((OUT / name).read_bytes()).decode()


def test_disasm(page, objdump):
    print('反組譯器 vs objdump(全部 16 位元編碼 + 隨機 32 位元編碼)')
    rnd = random.Random(1)
    words = []
    for op in range(0x10000):
        if op >> 11 in (0x1D, 0x1E, 0x1F) or (op >> 8 == 0xBF and op & 15) or (op >> 8 == 0x47 and op & 7):   # 32 位元前綴;IT 會改變後續解碼;BX/BLX 保留位元非 0 屬不可預測
            continue
        words.append((op, 0xBF00))
    for _ in range(4000):
        words.append((0xF000 | rnd.getrandbits(11), 0xD000 | (rnd.getrandbits(1) << 13) | (rnd.getrandbits(1) << 11) | rnd.getrandbits(11)))
    for r in range(13):
        for s in (0, 1, 2, 3, 5, 6, 7, 8, 9, 16, 20):
            words += [(0xF380 | r, 0x8800 | s), (0xF3EF, 0x8000 | r << 8 | s)]
    words += [(0xF3BF, x) for x in (0x8F4F, 0x8F5F, 0x8F6F)]
    raw = b''.join(a.to_bytes(2, 'little') + b.to_bytes(2, 'little') for a, b in words)
    f = OUT / 'allops.bin'
    f.write_bytes(raw)
    txt = subprocess.run([objdump, '-D', '-b', 'binary', '-marm', '-Mforce-thumb', str(f)], capture_output=True, text=True).stdout
    ref = {}
    for line in txt.splitlines():
        p = line.split('\t')
        if len(p) >= 3 and re.match(r'\s*[0-9a-f]+:$', p[0]):
            s = ' '.join(p[2:]).split(';')[0].split('@')[0]
            ref[int(p[0].strip()[:-1], 16)] = re.sub(r'\s+', ' ', re.sub(r'<.*?>', '', s)).strip()
    got = page.evaluate('ws => ws.map(([a, b], i) => disasm(a, b, i * 4).text)', words)
    bad, compared = [], 0
    for i, (op, op2) in enumerate(words):
        r, g = ref.get(i * 4, ''), got[i].replace('0x', '0x')
        norm = lambda s: re.sub(r'0x0*([0-9a-f]+)', lambda m: '0x' + m[1], re.sub(r'#0\]', ']', s)).replace(', ]', ']').replace('.n ', ' ')
        r, g = norm(r), norm(g)
        if g.startswith('.short'):
            # 我方視為未定義:objdump 應為未定義或 ARMv6-M 不具備的指令
            if not re.match(r'(@|\.short|\.inst|<UNDEF|cbn?z|nop|it|setend|cps|udf|hlt|nop \{|sevl|pop \{\}|push \{\}|$|undefined|bxns|blxns|setpan|dbg)', r) and 'UNDEF' not in r:
                bad.append((hex(op), g, r))
            continue
        compared += 1
        if r != g:
            bad.append((hex(op), hex(op2), g, r))
    check(f'{compared} 道指令文字一致', not bad, f'{len(bad)} 筆不同,例如 {list({b[-2].split()[0]: b for b in bad}.values())[:25]}')


def test_alu(page):
    print('ALU 結果與旗標(對照 Python 依定義計算的值)')
    rnd = random.Random(2)
    edge = [0, 1, 2, 31, 32, 33, 255, 256, 0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFF, 0xFFFFFF00]
    val = lambda: rnd.choice(edge) if rnd.random() < .6 else rnd.getrandbits(32)
    M = 0xFFFFFFFF
    s32 = lambda x: x - (1 << 32) if x >> 31 else x

    def addc(a, b, c):
        r = (a + b + c) & M
        return r, int(a + b + c > M), int(not -2**31 <= s32(a) + s32(b) + c < 2**31)

    def subc(a, b, c):   # a - b - (1-c)
        bo = 1 - c
        return (a - b - bo) & M, int(a >= b + bo), int(not -2**31 <= s32(a) - s32(b) - bo < 2**31)

    def shift(kind, a, n, c):
        if n == 0:
            return a, c
        if kind == 'lsl':
            return (a << n) & M, (a << n >> 32) & 1
        if kind == 'lsr':
            return a >> n, (a >> (n - 1)) & 1
        if kind == 'asr':
            return (s32(a) >> n) & M, (s32(a) >> (n - 1)) & 1
        k = n % 32
        r = ((a >> k) | (a << (32 - k))) & M if k else a
        return r, r >> 31

    cases, want = [], []
    for _ in range(40000):
        a, b, c, v = val(), val(), rnd.getrandbits(1), rnd.getrandbits(1)
        o = rnd.randrange(24)
        op, rd = None, None          # 一律以 r0=a, r1=b,結果在 r0
        nc, nv = c, v
        if o < 16:
            op = 0x4000 | o << 6 | 1 << 3
            keep = o in (8, 10, 11)
            if o == 0 or o == 8: r = a & b
            elif o == 1: r = a ^ b
            elif o in (2, 3, 4, 7): r, nc = shift({2: 'lsl', 3: 'lsr', 4: 'asr', 7: 'ror'}[o], a, b & 255, c)
            elif o == 5: r, nc, nv = addc(a, b, c)
            elif o == 6: r, nc, nv = subc(a, b, c)
            elif o == 9: r, nc, nv = subc(0, b, 1)
            elif o == 10: r, nc, nv = subc(a, b, 1)
            elif o == 11: r, nc, nv = addc(a, b, 0)
            elif o == 12: r = a | b
            elif o == 13: r = a * b & M
            elif o == 14: r = a & ~b & M
            else: r = ~b & M
            rd = a if keep else r
        elif o < 19:
            k, n = ('lsl', 'lsr', 'asr')[o - 16], rnd.randrange(32)
            op = (o - 16) << 11 | n << 6 | 1 << 3
            r, nc = shift(k, b, n if k == 'lsl' or n else 32, c)
            rd = r
        elif o == 19: op = 0x1800 | 1 << 6; r, nc, nv = addc(a, b, 0); rd = r
        elif o == 20: op = 0x1A00 | 1 << 6; r, nc, nv = subc(a, b, 1); rd = r
        else:
            i = rnd.randrange(256)
            op = {21: 0x2800, 22: 0x3000, 23: 0x3800}[o] | i
            r, nc, nv = addc(a, i, 0) if o == 22 else subc(a, i, 1)
            rd = a if o == 21 else r
        cases.append([op, a, b, c, v])
        want.append([rd, r >> 31, int(r == 0), nc, nv])
    got = page.evaluate('''cs => { const m = new Machine(), c = m.cpu; return cs.map(([op, a, b, C, V]) => {
      c.r[0] = a; c.r[1] = b; c.C = C; c.V = V; c.N = c.Z = 0; c.exec(op, 0x08000000); return [c.r[0], c.N, c.Z, c.C, c.V].map(x => +x); }); }''', cases)
    bad = [(hex(c[0]), c, g, w) for c, g, w in zip(cases, got, want) if g != w]
    check(f'{len(cases)} 組隨機測試', not bad, f'{len(bad)} 筆不同,例如 {bad[:3]}')


def test_algo(page):
    print('演算法韌體(對照同一份程式在主機上的輸出)')
    exe = OUT / 'algo_host.exe'
    subprocess.run(['gcc', '-O1', '-w', '-ffp-contract=off', '-msse2', '-mfpmath=sse', str(ROOT / 'tests/firmware/algo.c'), '-o', str(exe)], check=True)
    want = subprocess.run([str(exe)], capture_output=True, text=True).stdout
    sha = re.search(r'sha\s+(\w+)', want)
    eq('主機 SHA-256("abc") 為標準值', sha and sha[1], 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad')
    for o in ('-O0', '-Os', '-O3'):
        r = page.evaluate('''d => { const m = mk(d, 'a.elf'); const t = performance.now(); const s = m.run(3e8); const dt = performance.now() - t;
          return { out: m.semi, stop: s, mips: m.cpu.instrs / dt / 1000, n: m.cpu.instrs, logs: m.warns() }; }''', b64(f'algo{o}.elf'))
        check(f'algo {o}: {r["n"]:,} 道指令, {r["mips"]:.0f} MIPS', r['out'] == want and r['stop'] and r['stop']['kind'] == 'exit', f'{r}\n--- 應為\n{want}')


def test_periph(page):
    print('周邊與例外')
    r = page.evaluate('''d => { const m = mk(d, 'a.elf'); m.adcIn[1] = 1.65; const s = m.run(5e6);
      return { stop: s, res: Array.from({length: 24}, (_, i) => m.peek(m.sym.results + i * 4, 4)), logs: m.warns(), uart: m.uartOut }; }''', b64('periph.elf'))
    v = r['res']
    eq('執行完成', (v[18], r['stop'] and r['stop']['kind']), (0xD01E, 'bkpt'))
    eq('SysTick 中斷次數 / IPSR', (v[0], v[1]), (10, 15))
    eq('巢狀搶占與同級排隊順序 (1→3→2→4)', hex(v[2]), '0x1324')
    eq('PRIMASK 下 WFI 喚醒但不進 ISR', v[14], 1)
    eq('解除 PRIMASK 後補執行', v[4], 3)
    eq('迴圈週期 100×4−2+讀取 2', v[16], 400)
    eq('未開時脈的周邊讀寫無效', v[13], 0)
    check('時脈未開有警告', any('TIM6 的時脈尚未' in x for x in r['logs']), r['logs'])
    check(f'TIM6 20 次 × 800 週期 (量得 {v[5]})', 16000 <= v[5] <= 16080, v[5])
    eq('TIM6 中斷次數', v[6], 20)
    eq('TIM3 CC2 與更新旗標', v[12], 3)
    eq('SVC 參數與回傳值', v[7], 42 * 256 + 7)
    eq('ADC 1.65 V', v[9], 2048)
    eq('GPIO byte/halfword 寫入', hex(v[11]), '0x5a03')
    eq('EXTI 上升緣次數', v[15], 2)
    eq('Flash 抹除與寫入', hex(v[10]), '0x1234cafe')
    check(f'USART1 2 位元組 @9600 (量得 {v[17]})', 16660 <= v[17] <= 16700, v[17])
    eq('USART1 輸出', [(x[0], chr(x[1])) for x in r['uart']], [('USART1', 'O'), ('USART1', 'K')])
    eq('PendSV/PSP 任務切換', v[8], 1010)


def test_fault(page):
    print('錯誤偵測')
    d = b64('fault.elf')
    js = '''([d, mode, halt]) => { const m = mk(d, 'a.elf'); m.haltOnFault = halt; m.run(1e5); m.write(m.sym.mode, 4, mode);
      let s = m.run(3e6); return { s, pc: m.cpu.r[15], hf: m.peek(m.sym.hf, 4), csr: m.peek(m.sym.csr, 4) >>> 24, resets: m.resets, fault: m.cpu.lastFault, time: m.time, lockup: m.cpu.lockup }; }'''
    for mode, word in ((1, '未對齊'), (2, '無效位址'), (3, 'UDF'), (4, 'ARM 狀態'), (5, 'SVC'), (6, 'Flash')):
        r = page.evaluate(js, [d, mode, True])
        check(f'{word} → 停在 HardFault 並說明原因', bool(r['s']) and r['s']['kind'] == 'fault' and word in r['s']['text'], r)
        r = page.evaluate(js, [d, mode, False])
        eq(f'{word} → 進入 HardFault_Handler', (r['hf'], r['s'] and r['s']['text']), (1, '執行到 BKPT #2'))
    r = page.evaluate(js, [d, 9, False])
    check('HardFault 中再出錯 → Lockup', bool(r['s']) and r['s']['kind'] == 'lockup', r)
    r = page.evaluate(js, [d, 7, True])
    eq('IWDG 重置與旗標', (r['resets'], bool(r['csr'] & 0x20)), (['IWDG'], True))
    check(f'IWDG 逾時約 10 ms (量得 {r["time"] * 1000:.2f} ms)', 0.0099 < r['time'] < 0.0102, r)
    r = page.evaluate(js, [d, 8, True])
    eq('軟體重置與旗標', (r['resets'], bool(r['csr'] & 0x10)), (['SYSRESETREQ'], True))


def test_demo(page):
    print('示範韌體與載入格式')
    js = '''([d, n]) => { const m = mk(d, n); m.adcIn[0] = 2; m.run(48e6 * 0.05); const banner = m.text(); m.uartOut = [];
      m.sendUart('USART2', [116, 97, 102]); m.run(48e6 * 0.05); const reply = m.text();
      let edges = 0, last = m.gpio[0].level(5); for (let i = 0; i < 1000; i++) { m.run(48000); const l = m.gpio[0].level(5); if (l !== last) edges++; last = l; }
      const period0 = m.sym.period ? m.peek(m.sym.period, 4) : 0; m.setPin(2, 13, 0); m.run(48000); const period1 = m.sym.period ? m.peek(m.sym.period, 4) : 0;
      return { banner, reply, edges, period0, period1, pwm: m.timerPin(0, 6), logs: m.warns(), hclk: m.rcc.hclk, time: m.time }; }'''
    for ext in ('elf', 'hex', 'bin'):
        r = page.evaluate(js, [b64(f'demo.{ext}'), f'demo.{ext}'])
        ok = 'demo @ 48 MHz' in r['banner'] and re.search(r'uptime \d+ ms', r['reply']) and re.search(r'PA0 = (1999|2000) mV', r['reply']) and r['hclk'] == 48e6
        check(f'{ext}: 開機訊息、UART 指令、ADC', bool(ok), r)
        check(f'{ext}: LED 每秒 10 次翻轉 (量得 {r["edges"]})', r['edges'] in (9, 10), r)
        check(f'{ext}: 沒有任何警告', not r['logs'], r['logs'])
        if ext == 'elf':
            eq('按鍵 EXTI 切換週期', (r['period0'], r['period1']), (100, 500))
            check('PWM 頻率 1 kHz', bool(r['pwm']) and r['pwm']['freq'] == 1000, r['pwm'])
    for bad, name in (('QUJD', 'x.hex'), (base64.b64encode(b':0100000001FD\n:00000001FF').decode(), 'x.hex'), ('QUJD', 'x.txt')):
        msg = page.evaluate('([d, n]) => { try { mk(d, n); return null; } catch (e) { return e.message; } }', [bad, name])
        check(f'損壞的檔案會被拒絕:{msg}', bool(msg))


def test_svd(page):
    hits = glob.glob('C:/ST/STM32CubeIDE*/STM32CubeIDE/plugins/*productdb*/resources/cmsis/STMicroelectronics_CMSIS_SVD/STM32F0x0.svd')
    if not hits:
        print('略過 SVD 核對:找不到 STM32F0x0.svd')
        return
    print('暫存器位址與重置值(對照 ST 官方 SVD)')
    root = ET.parse(hits[-1]).getroot()
    P = {p.findtext('name'): p for p in root.iter('peripheral')}
    sim = page.evaluate('''() => { const m = new Machine(); return m.list.filter(p => p.regs && p.name !== 'PPB').map(p => [p.name, p.base, Object.entries(p.regs).map(([n, o]) => [n, o, p.read(o, true) >>> 0])]); }''')
    bad, count = [], 0
    for name, base, regs in sim:
        p = P['Flash' if name == 'FLASH' else name]
        if int(p.findtext('baseAddress'), 0) != base:
            bad.append((name, 'base'))
        src = P[p.get('derivedFrom')] if p.get('derivedFrom') else p
        svd = {}
        for x in src.iter('register'):
            svd[x.findtext('name').replace('_Output', '')] = (int(x.findtext('addressOffset'), 0), int(x.findtext('resetValue') or '0', 0))
        for rn, off, val in regs:
            count += 1
            s = svd.get(rn)
            if s is None:
                bad.append((name, rn, 'SVD 無此暫存器'))
            elif (name, rn) in KNOWN_SVD:
                continue
            elif s[0] != off:
                bad.append((name, rn, hex(off), hex(s[0])))
            elif s[1] != val and rn not in ('IDR', 'IDCODE'):
                bad.append((name, rn, 'reset', hex(val), hex(s[1])))
    check(f'{len(sim)} 個周邊、{count} 個暫存器', not bad, bad)


# SVD 本身的錯誤:CMSIS 標頭與參考手冊中 CRC_INIT 在 0x10;計時器 ARR 重置值為 0xFFFF
KNOWN_SVD = {('CRC', 'INIT')} | {(f'TIM{n}', 'ARR') for n in (1, 3, 6, 14, 15, 16, 17)}


def main():
    args = sys.argv[1:]
    if '--no-build' not in args:
        fw.main()
    only = [a for a in args if a != '--no-build']
    gcc = fw.find_gcc()
    objdump = gcc.replace('gcc.exe', 'objdump.exe') if gcc.endswith('.exe') else gcc[:-3] + 'objdump'
    with sync_playwright() as p:
        b = p.chromium.launch(channel='msedge')
        page = b.new_page()
        for f in ('cpu', 'disasm', 'loader', 'periph', 'machine'):
            page.add_script_tag(path=str(ROOT / f'js/{f}.js'))
        page.add_script_tag(content=HARNESS)
        tests = {'disasm': lambda p: test_disasm(p, objdump), 'alu': test_alu, 'algo': test_algo, 'periph': test_periph, 'fault': test_fault, 'demo': test_demo, 'svd': test_svd}
        for name in only or tests:
            tests[name](page)
        b.close()
    print(f'\n{"全部通過" if not fails else "失敗 " + str(len(fails)) + " 項:" + ", ".join(fails)}')
    sys.exit(bool(fails))


if __name__ == '__main__':
    main()
