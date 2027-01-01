"""由電腦上的 STM32CubeMX 資料庫與 CMSIS 標頭產生晶片事實表(MCUSimulator/core/gen/*.inc)。
用法:python MCUSimulator/tools/gen_chips.py   產物已納入專案,一般建置不需要執行。"""
import glob, re, sys, xml.etree.ElementTree as ET
from pathlib import Path

OUT = Path(__file__).resolve().parents[1] / 'core/gen'
REPO = Path.home() / 'STM32Cube/Repository'
NS = '{http://mcd.rou.st.com/modules.php?name=mcu}'


def latest(pat):
    hits = sorted(glob.glob(str(pat)), key=lambda p: [int(x) for x in re.findall(r'\d+', p)])
    return Path(hits[-1]) if hits else sys.exit(f'找不到 {pat}')


DB = latest('C:/ST/STM32CubeIDE*/STM32CubeIDE/plugins/com.st.stm32cube.common.mx_*/db/mcu/IP')


def xml(name):
    r = ET.parse(DB / name).getroot()
    for x in r.iter():
        x.tag = x.tag.replace(NS, '')
    return r


def header(path):
    """以 #define 展開求出 *_BASE、*_IRQn、RCC 致能/重置位元"""
    t = path.read_text(encoding='utf-8', errors='replace')
    d = dict(re.findall(r'^#define +(\w+_BASE) +\(?([^/\n]+?)\)? *(?:/\*.*)?$', t, re.M))
    val = {}

    def ev(n):
        if n not in val:
            e = re.sub(r'(0x[0-9A-Fa-f]+|\d+)UL?', r'\1', d[n])
            val[n] = eval(re.sub(r'[A-Za-z_]\w*_BASE', lambda m: str(ev(m[0])), e.replace('(', '').replace(')', '')))
        return val[n]
    for n in d:
        try:
            ev(n)
        except (SyntaxError, KeyError, NameError):
            pass
    irq = {n: int(v) for n, v in re.findall(r'^ +(\w+)_IRQn += (\d+)', t, re.M)}
    rcc = {}
    for reg, kind, name, b in re.findall(r'^#define RCC_(\w+?)(ENR\d?|RSTR\d?)_(\w+?)(?:EN|RST)_Pos +\((\d+)U\)', t, re.M):
        rcc.setdefault(name, {})[kind[:2]] = (reg + kind, int(b))
    return val, irq, rcc


SIG = {'TX': 0, 'RX': 1, 'SCK': 2, 'NSS': 3, 'MOSI': 0, 'MISO': 1, 'SCL': 0, 'SDA': 1}


def pins(name, chip):
    rows = []
    for p in xml(name).iter('GPIO_Pin'):
        m = re.match(r'P([A-K])(\d+)', p.get('Name'))
        if not m:
            continue
        for s in p.iter('PinSignal'):
            af = re.search(r'GPIO_AF(\d+)_', ''.join(v.text or '' for v in s.iter('PossibleValue')))
            f = re.fullmatch(r'(TIM\d+)_CH(\d)(N?)|(LPTIM\d)_OUT|((?:LP)?US?ART\d)_(TX|RX)|(SPI\d|I2C\d)_(SCK|MISO|MOSI|SCL|SDA|NSS)', s.get('Name'))
            if not af or not f:
                continue
            if f[1]:
                if int(f[2]) > 4:
                    continue
                per, sig = f[1], int(f[2]) - 1 + (4 if f[3] else 0)
            elif f[4]:
                continue
            elif f[5]:
                per, sig = f[5], SIG[f[6]]
            else:
                per, sig = f[7], SIG[f[8]]
            rows.append((ord(m[1]) - 65, int(m[2]), int(af[1]), per, sig))
    return sorted(set(rows))


def dma(name, maxreq):
    r = xml(name)
    req = {}
    for rm in r.findall('RefMode'):
        vals = set()
        for p in rm.findall('Parameter'):
            if p.get('Name') in ('Request', 'Channel'):
                vals |= {(tuple(c.get('Expression') for c in p.findall('Condition')), v.text) for v in p.findall('PossibleValue')}
        req[rm.get('Name')] = vals
    rows = []
    for m in r.iter('Mode'):
        c = re.fullmatch(r'DMA(\d)_(?:Channel|Stream)(\d)', m.get('Name') or '')
        if not c:
            continue
        for s in m.iter('Mode'):
            n = s.get('Name')
            if n == m.get('Name') or n == 'MEMTOMEM':
                continue
            ref = [x.get('Name') for x in s.iter('RefMode')] or [n]
            rows.append((int(c[1]), int(c[2]), n, ref, [sorted(req.get(x, ())) for x in ref]))
    return rows


RCC_OFF = {
    'l476': dict(AHB1ENR=0x48, AHB2ENR=0x4C, AHB3ENR=0x50, APB1ENR1=0x58, APB1ENR2=0x5C, APB2ENR=0x60,
                 AHB1RSTR=0x28, AHB2RSTR=0x2C, AHB3RSTR=0x30, APB1RSTR1=0x38, APB1RSTR2=0x3C, APB2RSTR=0x40),
    'f746': dict(AHB1ENR=0x30, AHB2ENR=0x34, AHB3ENR=0x38, APB1ENR=0x40, APB2ENR=0x44,
                 AHB1RSTR=0x10, AHB2RSTR=0x14, AHB3RSTR=0x18, APB1RSTR=0x20, APB2RSTR=0x24)}
DSIG = {'TX': 0, 'RX': 1, 'UP': 0, 'CH1': 1, 'CH2': 2, 'CH3': 3, 'CH4': 4, 'TRIG': 5, 'COM': 6}


def adc_pins(mcu):
    rows = set()
    for p in ET.parse(DB.parent / mcu).getroot().iter(NS + 'Pin'):
        m = re.match(r'P([A-K])(\d+)', p.get('Name'))
        for s in p.iter(NS + 'Signal'):
            a = re.fullmatch(r'ADC(\d)_IN(\d+)', s.get('Name'))
            if m and a:
                rows.add((int(a[1]), int(a[2]), ord(m[1]) - 65, int(m[2])))
    return sorted(rows)


def emit(chip, hdr, gpio, dmaf, mcu):
    base, irq, rcc = header(hdr)
    alias = {'FLASH_R': 'FLASH', 'QSPI_R': 'QUADSPI', 'FMC_R': 'FMC'}
    o = [f'// 由 MCUSimulator/tools/gen_chips.py 產生,請勿手動編輯。來源:{hdr.name}、{gpio}、{dmaf}、{mcu}', f'static const ChipFacts {chip}Facts = {{', '{']
    for n, b in base.items():
        n = alias.get(n[:-5], n[:-5])
        if n in ('FLASH', 'FMC', 'QSPI') and b in (0x08000000, 0x60000000, 0x90000000):
            continue
        key = {'QUADSPI': 'QSPI'}.get(n, n)
        g = rcc.get(key) or rcc.get(re.sub(r'\d$', '', key)) or rcc.get(key + '1') or {}
        en, rs = g.get('EN'), g.get('RS')
        if 0x40000000 <= b < 0x60000000 or b >= 0xA0000000:
            if re.search(r'PERIPH|_(Block|Layer|Channel|Stream)|_BB', n):
                continue
            o.append(f'  {{"{n}", 0x{b:08X}, {RCC_OFF[chip][en[0]] if en else -1}, {en[1] if en else 0}, {RCC_OFF[chip].get(rs[0], -1) if rs else -1}}},')
    o += ['}, {'] + [f'  {{"{n}", {v}}},' for n, v in irq.items()] + ['}, {']
    o += [f'  {{{a}, {b}, {c}, "{d}", {e}}},' for a, b, c, d, e in pins(gpio, chip)] + ['}, {']
    seen = set()
    for ctrl, ch, name, _, rq in dma(dmaf, 7):
        r = int(rq[0][0][1].rsplit('_', 1)[1])
        m = re.fullmatch(r'(\w+?\d?)(?:_((?:TX|RX|UP|CH\d|TRIG|COM)(?:/(?:TX|RX|UP|CH\d|TRIG|COM))*))?', name.split(':')[0])
        if r > 7 or not m:
            continue
        for s in (m[2] or '').split('/'):
            k = (ctrl, ch, r, m[1], DSIG.get(s, 0))
            if k not in seen:
                seen.add(k)
                o.append('  {%d, %d, %d, "%s", %d},' % k)
    o += ['}, {'] + ['  {%d, %d, %d, %d},' % x for x in adc_pins(mcu)] + ['}};', '']
    OUT.mkdir(exist_ok=True)
    (OUT / f'{chip}.inc').write_text('\n'.join(o), encoding='utf-8', newline='\n')
    print(chip, len(o), 'lines')


if __name__ == '__main__':
    inc = 'Drivers/CMSIS/Device/ST'
    emit('l476', latest(REPO / 'STM32Cube_FW_L4_V*' / inc / 'STM32L4xx/Include/stm32l476xx.h'), 'GPIO-STM32L47x_gpio_v1_0_Modes.xml', 'DMA-STM32L4A6_dma_v1_1_Modes.xml', 'STM32L476V(C-E-G)Tx.xml')
    emit('f746', latest(REPO / 'STM32Cube_FW_F7_V*' / inc / 'STM32F7xx/Include/stm32f746xx.h'), 'GPIO-STM32F746_gpio_v1_0_Modes.xml', 'DMA-STM32F777_dma_v2_0_Modes.xml', 'STM32F746NGHx.xml')
