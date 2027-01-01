'use strict';
/* 韌體載入:ELF32 (.elf/.axf,含符號)、Intel HEX、raw binary。
 * 回傳 { segments: [{addr, data}], symbols: [{addr, size, name, type}], mapping?: [{addr, data}], format } */
const Loader = {
  load(buf, name) {
    const u8 = new Uint8Array(buf);
    if (u8.length === 0) throw new Error('檔案是空的');
    if (u8.length > 52 && u8[0] === 0x7F && u8[1] === 0x45 && u8[2] === 0x4C && u8[3] === 0x46) return Loader.elf(u8);
    if (/\.(hex|ihex|ihx)$/i.test(name)) return Loader.hex(new TextDecoder('latin1').decode(u8));
    if (/\.bin$/i.test(name)) return { format: 'BIN', segments: [{ addr: 0x08000000, data: u8 }], symbols: [] };
    throw new Error('無法辨識的格式,請使用 .elf / .axf / .hex / .bin');
  },

  hex(text) {
    const segments = [];
    let base = 0, cur = null, eof = false;
    text.split(/\r?\n/).forEach((line, i) => {
      line = line.trim();
      if (!line || eof) return;
      const bad = why => new Error(`HEX 第 ${i + 1} 行:${why}`);
      if (!/^:([0-9a-f]{2}){5,}$/i.test(line)) throw bad('格式錯誤');
      const b = [];
      for (let k = 1; k < line.length; k += 2) b.push(parseInt(line.substr(k, 2), 16));
      if (b.length !== b[0] + 5) throw bad('長度不符');
      if (b.reduce((a, x) => a + x, 0) & 0xFF) throw bad('校驗和錯誤');
      const off = (b[1] << 8) | b[2], data = b.slice(4, -1);
      switch (b[3]) {
        case 0: {
          const addr = (base + off) >>> 0;
          if (!cur || cur.addr + cur.data.length !== addr) { cur = { addr, data: [] }; segments.push(cur); }
          for (const x of data) cur.data.push(x);
          break;
        }
        case 1: eof = true; break;
        case 2: base = ((data[0] << 8) | data[1]) << 4; break;
        case 4: base = ((data[0] << 24) | (data[1] << 16)) >>> 0; break;
        case 3: case 5: break;
        default: throw bad(`不支援的記錄類型 ${b[3]}`);
      }
    });
    if (!eof) throw new Error('HEX 缺少結尾記錄,檔案可能不完整');
    if (!segments.length) throw new Error('HEX 沒有任何資料');
    return { format: 'HEX', segments: segments.map(s => ({ addr: s.addr, data: Uint8Array.from(s.data) })), symbols: [] };
  },

  elf(u8) {
    const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
    const w = o => dv.getUint32(o, true), h = o => dv.getUint16(o, true);
    if (u8[4] !== 1 || u8[5] !== 1) throw new Error('只支援 32 位元 little-endian ELF');
    if (h(18) !== 40) throw new Error('這不是 ARM 的 ELF 檔');
    if (h(16) !== 2) throw new Error('請載入連結完成的執行檔,而不是 .o 目的檔');
    const segments = [], symbols = [], mapping = [];
    const phoff = w(28), shoff = w(32), phes = h(42), phn = h(44), shes = h(46), shn = h(48);
    for (let i = 0; i < phn; i++) {
      const p = phoff + i * phes;
      const size = w(p + 16);
      if (w(p) !== 1 || !size) continue;
      const off = w(p + 4);
      if (off + size > u8.length) throw new Error('ELF 檔案不完整');
      segments.push({ addr: w(p + 12), data: u8.slice(off, off + size) });
    }
    for (let i = 0; i < shn; i++) {
      const s = shoff + i * shes;
      if (w(s + 4) !== 2) continue;                       // SHT_SYMTAB
      const off = w(s + 16), size = w(s + 20), strOff = w(shoff + w(s + 24) * shes + 16);
      for (let o = off; o < off + size; o += 16) {
        const type = u8[o + 12] & 15, shndx = h(o + 14);
        if (shndx === 0 || shndx >= 0xFF00 || type > 2) continue;
        let e = strOff + w(o);
        const st = e;
        while (u8[e]) e++;
        const name = new TextDecoder().decode(u8.subarray(st, e));
        if (/^\$[dt](\.|$)/.test(name)) { mapping.push({ addr: w(o + 4), data: name[1] === 'd' }); continue; }
        if (!name || name[0] === '$') continue;
        const func = type === 2;
        symbols.push({ addr: func ? (w(o + 4) & ~1) >>> 0 : w(o + 4), size: w(o + 8), name, type: func ? 'func' : type === 1 ? 'object' : 'label' });
      }
    }
    if (!segments.length) throw new Error('ELF 沒有可載入的區段');
    return { format: 'ELF', segments, symbols, mapping: mapping.sort((a, b) => a.addr - b.addr) };
  },
};
