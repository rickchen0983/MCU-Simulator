"""編譯示範與測試韌體。用法:python tools/build.py
編譯器搜尋順序:環境變數 ARM_GCC → PATH → STM32CubeIDE 的安裝目錄。"""
import base64, glob, os, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'build'


def find_gcc():
    if os.environ.get('ARM_GCC'):
        return os.environ['ARM_GCC']
    hit = shutil.which('arm-none-eabi-gcc')
    if hit:
        return hit
    hits = sorted(glob.glob('C:/ST/STM32CubeIDE*/STM32CubeIDE/plugins/*gnu-tools-for-stm32*/tools/bin/arm-none-eabi-gcc.exe'))
    if hits:
        return hits[-1]
    sys.exit('找不到 arm-none-eabi-gcc,請設定環境變數 ARM_GCC')


def build(gcc, name, sources, opt='-Os', extra=()):
    c = ROOT / 'firmware/common'
    elf = OUT / f'{name}.elf'
    cmd = [gcc, '-mcpu=cortex-m0', '-mthumb', opt, '-g', '-Wall', '-ffunction-sections', '-fdata-sections', f'-I{c}',
           str(c / 'startup.c'), *map(str, sources), '-o', str(elf), f'-T{c / "stm32f030r8.ld"}',
           '-nostartfiles', '--specs=nano.specs', '-Wl,--gc-sections', *extra]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f'{name} 編譯失敗:\n{r.stderr}')
    return elf, r.stderr


def main():
    gcc = find_gcc()
    OUT.mkdir(exist_ok=True)
    t = ROOT / 'tests/firmware'
    jobs = [('demo', [ROOT / 'firmware/demo/main.c'], '-Os'), ('periph', [t / 'periph.c'], '-O1'), ('fault', [t / 'fault.c'], '-O1')]
    jobs += [(f'algo{o}', [t / 'algo.c', t / 'semi.c'], o) for o in ('-O0', '-Os', '-O3')]
    with ThreadPoolExecutor() as ex:
        for elf, warn in ex.map(lambda j: build(gcc, *j), jobs):
            print(elf.name, elf.stat().st_size, 'bytes', warn.strip())
    objcopy = gcc.replace('gcc.exe', 'objcopy.exe') if gcc.endswith('.exe') else gcc[:-3] + 'objcopy'
    for fmt, ext in (('ihex', 'hex'), ('binary', 'bin')):
        subprocess.run([objcopy, '-O', fmt, str(OUT / 'demo.elf'), str(OUT / f'demo.{ext}')], check=True)
    # 內嵌到網頁的示範韌體:去除除錯資訊但保留符號
    small = OUT / 'demo-embed.elf'
    subprocess.run([objcopy, '--strip-debug', str(OUT / 'demo.elf'), str(small)], check=True)
    data = base64.b64encode(small.read_bytes()).decode()
    (ROOT / 'js/demo.js').write_text(f"// 由 tools/build.py 從 firmware/demo/main.c 產生,請勿手動編輯\nconst DEMO_ELF = '{data}';\n", encoding='utf-8')


if __name__ == '__main__':
    main()
