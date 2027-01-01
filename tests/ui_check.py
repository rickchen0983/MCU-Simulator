"""以 Edge 實際操作介面並截圖。用法:python tests/ui_check.py [截圖目錄]"""
import sys
from pathlib import Path
from playwright.sync_api import sync_playwright
ROOT = Path(__file__).resolve().parent.parent
sys.stdout.reconfigure(encoding='utf-8')
shots = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build'
with sync_playwright() as p:
    b = p.chromium.launch(channel='msedge')
    pg = b.new_page(viewport={'width': 1500, 'height': 900})
    errs = []
    pg.on('pageerror', lambda e: errs.append(str(e)))
    pg.on('console', lambda m: errs.append(m.text) if m.type == 'error' else None)
    pg.goto((ROOT / 'index.html').as_uri())
    txt = lambda s: pg.inner_text(s)
    assert '已載入' in txt('#state')
    pg.click('#btnStep'); pg.click('#btnStep')
    assert pg.locator('#regs .chg').count() > 0
    pg.fill('#goto', 'main'); pg.press('#goto', 'Enter')
    pg.locator('.ln:has-text("main:") + .ln .bp').first.click()
    pg.click('#btnRun'); pg.wait_for_function("document.getElementById('state').textContent.includes('暫停')")
    assert '中斷點' in txt('#notice') and 'main' in txt('#calls'), (txt('#notice'), txt('#calls'))
    pc = pg.evaluate('m.cpu.r[15]')
    for _ in range(12):
        pg.click('#btnOver'); pg.wait_for_function('!running')
    assert 'main' in txt('#calls li:first-child'), txt('#calls')
    print('單步/中斷點/跨越 正常;跨越 12 次後:', txt('#calls').split('\n')[0], txt('#stats'))
    pg.screenshot(path=str(shots / 'ui-paused.png'))
    pg.click('#btnRun'); pg.wait_for_timeout(2500)
    print('即時速度:', txt('#stats'))
    for cmd in ('t', 'a'):
        pg.fill('#uartIn', cmd); pg.press('#uartIn', 'Enter')
    pg.wait_for_function("document.getElementById('uartOut').textContent.includes('mV')", timeout=5000)
    box = pg.locator('#b1').bounding_box()
    pg.mouse.move(box['x'] + 9, box['y'] + 9); pg.mouse.down(); pg.wait_for_timeout(200)
    assert pg.evaluate("m.peek(fw.objects.find(o=>o.name==='period').addr,4)") == 100
    pg.mouse.up()
    pg.screenshot(path=str(shots / 'ui-running.png'))
    for t in ('vars', 'mem', 'per', 'log'):
        pg.click(f'[data-tab={t}]')
    pg.click('[data-tab=vars]'); pg.locator('#vars tr:has-text("period") button').click()
    pg.mouse.move(box['x'] + 9, box['y'] + 9); pg.mouse.down(); pg.wait_for_function('!running', timeout=5000); pg.mouse.up()
    assert '監看點' in txt('#notice'), txt('#notice')
    print('監看點:', txt('#notice'))
    pg.click('#btnOut'); pg.wait_for_function('!running')
    pg.locator('#bps button:has-text("移除")').last.click()
    pg.click('#btnRun'); pg.click('[data-tab=uart]'); pg.fill('#uartIn', 'x'); pg.press('#uartIn', 'Enter')
    pg.wait_for_function("document.getElementById('state').textContent==='HardFault'", timeout=5000)
    assert 'command' in txt('#notice') and pg.evaluate('Number.isInteger(m.now)')
    print('錯誤診斷:', txt('#notice'))
    pg.click('[data-tab=log]')
    pg.emulate_media(color_scheme='dark')
    pg.screenshot(path=str(shots / 'ui-fault-dark.png'))
    pg.click('#btnReset')
    assert pg.locator('#regs .chg').count() == 0
    for f in ('demo.hex', 'demo.bin', 'periph.elf'):
        pg.set_input_files('#file', str(ROOT / 'build' / f)); pg.wait_for_function(f"document.getElementById('fwName').textContent.includes('{f}')")
    pg.emulate_media(color_scheme='light'); pg.set_viewport_size({'width': 390, 'height': 844}); pg.wait_for_timeout(200)
    assert pg.evaluate('document.documentElement.scrollWidth') <= 390, '窄螢幕水平溢出'
    pg.screenshot(path=str(shots / 'ui-mobile.png'))
    assert not errs, errs
    print('介面檢查通過')
    b.close()
