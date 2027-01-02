"""以 ST 官方 STM32Cube 範例驗證 L476 / F746 的周邊模型。原始碼直接取自本機的 STM32Cube Repository,不會修改其內容。
用法:python MCUSimulator/tests/st_examples.py [名稱片段...]
專案的檔案清單、標頭路徑、巨集與連結腳本都由 STM32CubeIDE / SW4STM32 專案檔讀出;編譯結果快取在 build/examples。"""
import html, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'MCUSimulator/tools')]
from build_fw import CPU, find_gcc  # noqa: E402

REPO = Path(os.environ.get('STM32CUBE', Path.home() / 'STM32Cube/Repository'))
EXE = str(ROOT / 'build/qt/mcusim.exe')
L4 = sorted(REPO.glob('STM32Cube_FW_L4*/Projects/32L476GDISCOVERY'))[-1]
F7 = sorted(REPO.glob('STM32Cube_FW_F7*/Projects/STM32746G-Discovery'))[-1]
POOL = ThreadPoolExecutor(6)


def build(chip, rel):
    src = (L4 if chip == 'l476' else F7) / rel
    out = ROOT / 'build/examples' / f'{chip}-{src.name}'
    elf = out / 'fw.elf'
    if elf.exists():
        return elf
    out.mkdir(parents=True, exist_ok=True)
    proj = next(p for p in [*src.glob('STM32CubeIDE/.project'), *src.glob('SW4STM32/*/.project')]).parent
    text = (proj / '.project').read_text(encoding='utf-8')
    files = set()
    for loc in re.findall(r'<location(?:URI)?>([^<]+)<', text):
        m = re.match(r'PARENT-(\d+)-PROJECT_LOC/(.*)', loc.replace('$%7B', '').replace('%7D', ''))
        if m:
            files.add((proj.joinpath(*['..'] * int(m[1])) / m[2]).resolve())
    files |= {p.resolve() for p in proj.rglob('*') if p.suffix in ('.c', '.s', '.S')}
    files = sorted(f for f in files if f.suffix in ('.c', '.s', '.S') and f.exists())
    cp = html.unescape((proj / '.cproject').read_text(encoding='utf-8'))
    vals = re.findall(r'<listOptionValue[^>]*value="([^>]*?)"\s*/?>', cp)
    inc = {str((proj / 'Debug' / v.strip('"')).resolve()) for v in vals if '/' in v and (proj / 'Debug' / v.strip('"')).is_dir()} | {str((src / 'Inc').resolve())}
    defs = {v for v in vals if re.fullmatch(r'[A-Za-z_]\w*(=\w+)?', v) and not v.startswith('lib') and v not in ('c', 'm', 'nosys', 'gcc')}
    flags = [*CPU[chip], '-mthumb', '-Os', '-g', '-w', '-ffunction-sections', '-fdata-sections', *[f'-I{i}' for i in sorted(inc)], *[f'-D{d}' for d in sorted(defs)]]

    def cc(f):
        o = out / (f.stem + '.o')
        r = subprocess.run([find_gcc(), *flags, *(['-x', 'assembler-with-cpp'] if f.suffix != '.c' else []), '-c', str(f), '-o', str(o)], capture_output=True, text=True, errors='replace')
        if r.returncode:
            raise RuntimeError(r.stderr[-1500:])
        return str(o)
    objs = list(POOL.map(cc, files))
    ld = next(proj.glob('*FLASH*.ld'), None) or next(proj.glob('*.ld'))
    r = subprocess.run([find_gcc(), *CPU[chip], '-mthumb', *objs, '-o', str(elf), f'-T{ld}', '--specs=nano.specs', '--specs=nosys.specs', '-Wl,--gc-sections', '-lc', '-lm'], capture_output=True, text=True, errors='replace')
    if r.returncode:
        raise RuntimeError(r.stderr[-1500:])
    return elf


BOARD = {'l476': 'l476g-disco', 'f746': 'f746g-disco'}


def run(chip, elf, *args):
    r = subprocess.run([EXE, str(elf), '--board', BOARD[chip], *args], capture_output=True, timeout=55)
    return r.returncode, r.stdout.decode('utf-8', 'replace'), r.stderr.decode('utf-8', 'replace')


def key(pin, ms, hold=60):
    return ['--pin', f'{pin}=1@{ms}ms', '--pin', f'{pin}=0@{ms + hold}ms']


def probe(err, pin):
    """回傳 (邊緣數, 頻率, 結束電位)"""
    m = re.search(rf'\[{pin}\] (\d+) 個邊緣(?:,([\d.e+-]+) Hz)?.*結束時為 (\w)', err)
    return int(m[1]), float(m[2] or 0), m[3]


GREEN, RED, LD1 = 'PE8', 'PB2', 'PI1'
on = lambda p: (f'{p} 亮', lambda e, _: probe(e, p)[2] == '1')
off = lambda p: (f'{p} 滅', lambda e, _: probe(e, p)[2] == '0')
blink = lambda p, hz: (f'{p} 閃爍 {hz} Hz', lambda e, _: abs(probe(e, p)[1] / hz - 1) < 0.02)
edges = lambda p, n: (f'{p} 至少 {n} 個邊緣', lambda e, _: probe(e, p)[0] >= n)
period = lambda p, ms: (f'{p} 週期 {ms} ms', lambda e, _: abs(float(re.search(rf'\[{p}\].*~([\d.]+) ms', e)[1]) - ms) < 2)
text = lambda s: (f'玻璃 LCD 顯示 {s!r}', lambda e, _: f'[LCD] "{s}"' in e)
clean = ('沒有錯誤', lambda e, rc: rc == 0 and '[錯誤]' not in e)


def colours(*want):
    """畫面必須含有這些顏色(R, G, B)各至少 500 像素"""
    def f(e, _, shot=None):
        d = shot.read_bytes()[54:]
        return all(d.count(bytes((b, g, r, 255))) >= 500 for r, g, b in want)
    return f'畫面含 {want}', f


L, F = 'Examples/', 'Examples/'
CASES = [
    ('l476', L + 'GPIO/GPIO_IOToggle', '1s', [], [blink(RED, 2.475), blink(GREEN, 2.475)]),
    ('l476', L + 'GPIO/GPIO_EXTI', '300ms', key('PA0', 50) + key('PA0', 150) + key('PA0', 250, 20), [on(RED), edges(RED, 4)]),
    ('l476', L + 'CRC/CRC_Example', '200ms', [], [on(GREEN), off(RED)]),
    ('l476', L + 'CRC/CRC_UserDefinedPolynomial', '200ms', [], [on(GREEN), off(RED)]),
    ('l476', L + 'FLASH/FLASH_EraseProgram', '12s', [], [on(RED), off(GREEN)]),
    ('l476', L + 'FLASH/FLASH_FastProgram', '12s', [], [on(RED), off(GREEN)]),
    ('l476', L + 'RCC/RCC_ClockConfig', '1s', [], [blink(GREEN, 4.95)]),
    ('l476', L + 'QSPI/QSPI_ReadWrite_IT', '6s', [], [off(RED), edges(GREEN, 8)]),
    ('l476', L + 'QSPI/QSPI_ReadWrite_DMA', '6s', [], [off(RED), edges(GREEN, 8)]),
    ('l476', L + 'QSPI/QSPI_MemoryMapped', '6s', [], [off(RED), edges(GREEN, 8)]),
    ('l476', L + 'QSPI/QSPI_ExecuteInPlace', '3s', [], [blink(GREEN, 2.475), blink(RED, 2.475)]),
    ('l476', 'Applications/FreeRTOS/FreeRTOS_ThreadCreation', '5s', [], [blink(RED, 2.5), edges(GREEN, 5)]),
    ('l476', L + 'BSP', '20500ms', key('PA5', 20000), [text('   LED')]),
    ('l476', L + 'BSP', '30s', key('PA5', 20000) + key('PA5', 21000) + key('PA5', 22000) + key('PA5', 23000) + key('PA2', 24500), [text('STABLE')]),
    ('l476', L + 'BSP', '40s', key('PA3', 20000) + key('PA2', 23000), [edges(GREEN, 10), off(RED)]),
    ('f746', F + 'ADC/ADC_RegularConversion_DMA', '50ms', ['--adc', 'PF10=1.65'], [on(LD1), ('ADC 讀值約 2048', lambda e, _: abs(int(re.search(r'uhADCxConvertedValue\] (\w+)', e)[1][-4:], 16) - 2048) < 3)], ['--dump', 'uhADCxConvertedValue']),
    ('f746', F + 'DAC/DAC_SignalsGeneration', '200ms', key('PI11', 50), [clean]),
    ('f746', F + 'DMA/DMA_FLASHToRAM', '50ms', [], [on(LD1)]),
    ('f746', F + 'DMA2D/DMA2D_MemToMemWithBlending', '200ms', [], [on(LD1)]),
    ('f746', F + 'DMA2D/DMA2D_MemToMemWithPFC', '200ms', [], [on(LD1)]),
    ('f746', F + 'FLASH/FLASH_EraseProgram', '12s', [], [on(LD1)]),
    ('f746', F + 'FMC/FMC_SDRAM', '100ms', [], [on(LD1)]),
    ('f746', F + 'HAL/HAL_TimeBase_RTC_ALARM', '5500ms', [], [period(LD1, 2002), edges(LD1, 7)]),
    ('f746', F + 'HAL/HAL_TimeBase_RTC_WKUP', '5500ms', [], [period(LD1, 2002), edges(LD1, 7)]),
    ('f746', F + 'HAL/HAL_TimeBase_TIM', '5500ms', [], [period(LD1, 2002), edges(LD1, 7)]),
    ('f746', F + 'LTDC/LTDC_Display_1Layer', '100ms', [], [off(LD1), clean]),
    ('f746', F + 'LTDC/LTDC_Display_2Layers', '100ms', [], [off(LD1), colours((255, 0, 0), (0, 0, 255), (0, 255, 0))]),
    ('f746', F + 'QSPI/QSPI_ReadWrite_IT', '4s', [], [edges(LD1, 7)]),
    ('f746', F + 'QSPI/QSPI_ExecuteInPlace', '3s', [], [edges(LD1, 12)]),
    ('f746', F + 'TIM/TIM_TimeBase', '2200ms', [], [edges(LD1, 4)]),
    ('f746', F + 'RCC/RCC_ClockConfig', '1s', [], [edges(LD1, 9)]),
    ('f746', 'Applications/FatFs/FatFs_uSD', '12s', [], [on(LD1), clean], ['--sd', str(ROOT / 'MCUSimulator/firmware')]),
    ('f746', F + 'BSP', '300ms', [], [colours((255, 255, 255), (0, 0, 255), (0, 0, 128))]),
    ('f746', 'Applications/FreeRTOS/FreeRTOS_DelayUntil', '1900ms', [], [edges(LD1, 9)]),
    ('f746', 'Applications/FreeRTOS/FreeRTOS_Mail', '2200ms', [], [edges(LD1, 9)]),
    ('f746', 'Applications/FreeRTOS/FreeRTOS_SemaphoreFromISR', '300ms', key('PI11', 50, 20) + key('PI11', 120, 20), [edges(LD1, 4)]),
]


def main():
    names = sys.argv[1:]
    cases = [c for c in CASES if not names or any(n.lower() in c[1].lower() for n in names)]
    for c in {(c[0], c[1]) for c in cases}:
        build(*c)

    def one(ic):
        i, (chip, rel, time, args, checks, *extra) = ic
        elf = build(chip, rel)
        shot = elf.parent / f'shot{i}.bmp'
        cmd = ['--time', time, '--probe', 'PB2,PE8' if chip == 'l476' else 'PI1', *args, *(extra[0] if extra else [])]
        if chip == 'f746':
            cmd += ['--shot', str(shot)]
        try:
            rc, _, err = run(chip, elf, *cmd)
        except subprocess.TimeoutExpired:
            return rel, chip, ['執行逾時'], ''
        bad = []
        for name, f in checks:
            try:
                ok = f(err, rc, shot) if f.__code__.co_argcount == 3 else f(err, rc)
            except (TypeError, AttributeError) as ex:
                ok = False; name += f' ({ex})'
            if not ok:
                bad.append(name)
        return rel, chip, bad, err
    fails = 0
    with ThreadPoolExecutor(5) as ex:
        for rel, chip, bad, err in ex.map(one, enumerate(cases)):
            print(('  FAIL ' if bad else '  ok   ') + chip, rel.split('/')[-1], '、'.join(bad), flush=True)
            if bad:
                fails += 1; print(err[:1200])
    print(f'{len(cases) - fails} ok,{fails} FAIL')
    return fails != 0


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    sys.exit(main())
