"""編譯 Cortex-M4F / M7F 韌體。供測試與示範程式使用。"""
import subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
from build import OUT, find_gcc  # noqa: E402

COMMON = ROOT / 'MCUSimulator/firmware/common'
CPU = {'l476': ['-mcpu=cortex-m4', '-mfpu=fpv4-sp-d16', '-mfloat-abi=hard'], 'f746': ['-mcpu=cortex-m7', '-mfpu=fpv5-sp-d16', '-mfloat-abi=hard']}


def build(chip, name, sources, opt='-O2', extra=(), startup=None, ld=None):
    OUT.mkdir(exist_ok=True)
    elf = OUT / f'{name}.elf'
    cmd = [find_gcc(), *CPU[chip], '-mthumb', opt, '-g', '-ffunction-sections', '-fdata-sections', str(startup or COMMON / 'startup_v7.c'), *map(str, sources),
           '-o', str(elf), f'-T{ld or COMMON / f"stm32{chip}.ld"}', '-nostartfiles', '--specs=nano.specs', '-Wl,--gc-sections', '-Wl,--no-warn-rwx-segments', *extra, '-lm']
    r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace')
    if r.returncode:
        r = subprocess.run([c for c in cmd if 'rwx' not in c], capture_output=True, text=True, encoding='utf-8', errors='replace')   # 舊版連結器沒有此選項
    if r.returncode:
        raise SystemExit(f'{name} 編譯失敗:\n{r.stderr[-6000:]}')
    return elf


def demos():
    fw = ROOT / 'MCUSimulator/firmware'
    inc = [f'-I{fw}', f'-I{COMMON}', '-Wall', '-Wextra']
    return [build('l476', 'demo_l476', [fw / 'demo_l476.c'], '-O2', ['-DSTM32L476', *inc]), build('f746', 'demo_f746', [fw / 'demo_f746.c'], '-O2', ['-DSTM32F746', *inc])]


if __name__ == '__main__':
    for e in demos():
        print(e)
