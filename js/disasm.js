'use strict';
/*
 * ARMv6-M 反組譯器。語法與 arm-none-eabi-objdump 一致,方便直接對照。
 * 回傳 { size, text, target?, literal? }
 */
const COND = ['eq', 'ne', 'cs', 'cc', 'mi', 'pl', 'vs', 'vc', 'hi', 'ls', 'ge', 'lt', 'gt', 'le'];
const REG = ['r0', 'r1', 'r2', 'r3', 'r4', 'r5', 'r6', 'r7', 'r8', 'r9', 'sl', 'fp', 'ip', 'sp', 'lr', 'pc'];
const SYSREG = { 0: 'CPSR_f', 1: 'IAPSR', 2: 'EAPSR', 3: 'PSR', 5: 'IPSR', 6: 'EPSR', 7: 'IEPSR', 8: 'MSP', 9: 'PSP', 16: 'PRIMASK', 20: 'CONTROL' };

function disasm(op, op2, pc) {
  const R = REG;
  const d = R[op & 7], n = R[(op >> 3) & 7], m = R[(op >> 6) & 7], d8 = R[(op >> 8) & 7];
  const imm8 = op & 0xFF, imm5 = (op >> 6) & 31;
  const one = (text, extra) => Object.assign({ size: 2, text }, extra);
  const undef = one(`.short 0x${op.toString(16).padStart(4, '0')}`);
  const br = (mn, t) => one(`${mn} 0x${(t >>> 0).toString(16)}`, { target: t >>> 0 });
  const list = (bits, extra) => {
    const a = [];
    for (let i = 0; i < 8; i++) if (bits & (1 << i)) a.push(R[i]);
    if (extra) a.push(extra);
    return `{${a.join(', ')}}`;
  };
  const mem = (mn, rt, base, off) => one(`${mn} ${rt}, [${base}, #${off}]`);

  switch (op >> 11) {
    case 0: return one(imm5 ? `lsls ${d}, ${n}, #${imm5}` : `movs ${d}, ${n}`);
    case 1: return one(`lsrs ${d}, ${n}, #${imm5 || 32}`);
    case 2: return one(`asrs ${d}, ${n}, #${imm5 || 32}`);
    case 3: return one(`${op & 0x200 ? 'subs' : 'adds'} ${d}, ${n}, ${op & 0x400 ? '#' + ((op >> 6) & 7) : m}`);
    case 4: return one(`movs ${d8}, #${imm8}`);
    case 5: return one(`cmp ${d8}, #${imm8}`);
    case 6: return one(`adds ${d8}, #${imm8}`);
    case 7: return one(`subs ${d8}, #${imm8}`);
    case 8: {
      if (!(op & 0x400)) {
        const mn = ['ands', 'eors', 'lsls', 'lsrs', 'asrs', 'adcs', 'sbcs', 'rors', 'tst', 'negs', 'cmp', 'cmn', 'orrs', 'muls', 'bics', 'mvns'][(op >> 6) & 15];
        return one(mn === 'muls' ? `muls ${d}, ${n}` : `${mn} ${d}, ${n}`);
      }
      const rm = R[(op >> 3) & 15], rd = R[(op & 7) | ((op >> 4) & 8)];
      switch ((op >> 8) & 3) {
        case 0: return one(`add ${rd}, ${rm}`);
        case 1: return one(`cmp ${rd}, ${rm}`);
        case 2: return one(op === 0x46C0 ? 'nop' : `mov ${rd}, ${rm}`);
        default: return op & 7 ? undef : one(`${op & 0x80 ? 'blx' : 'bx'} ${rm}`);
      }
    }
    case 9: return one(`ldr ${d8}, [pc, #${imm8 * 4}]`, { literal: ((((pc + 4) & ~3) >>> 0) + imm8 * 4) >>> 0 });
    case 10: case 11:
      return one(`${['str', 'strh', 'strb', 'ldrsb', 'ldr', 'ldrh', 'ldrb', 'ldrsh'][(op >> 9) & 7]} ${d}, [${n}, ${m}]`);
    case 12: return mem('str', d, n, imm5 * 4);
    case 13: return mem('ldr', d, n, imm5 * 4);
    case 14: return mem('strb', d, n, imm5);
    case 15: return mem('ldrb', d, n, imm5);
    case 16: return mem('strh', d, n, imm5 * 2);
    case 17: return mem('ldrh', d, n, imm5 * 2);
    case 18: return mem('str', d8, 'sp', imm8 * 4);
    case 19: return mem('ldr', d8, 'sp', imm8 * 4);
    case 20: return one(`add ${d8}, pc, #${imm8 * 4}`, { literal: ((((pc + 4) & ~3) >>> 0) + imm8 * 4) >>> 0, isAdr: true });
    case 21: return one(`add ${d8}, sp, #${imm8 * 4}`);
    case 22: case 23:
      switch ((op >> 8) & 15) {
        case 0: return one(`${op & 0x80 ? 'sub' : 'add'} sp, #${(op & 0x7F) * 4}`);
        case 2: return one(`${['sxth', 'sxtb', 'uxth', 'uxtb'][(op >> 6) & 3]} ${d}, ${n}`);
        case 4: case 5: return one(`push ${list(op, op & 0x100 ? 'lr' : '')}`);
        case 6: if ((op & 0xFFEF) === 0xB662) return one(op & 0x10 ? 'cpsid i' : 'cpsie i'); break;
        case 10: { const t = ['rev', 'rev16', '', 'revsh'][(op >> 6) & 3]; if (t) return one(`${t} ${d}, ${n}`); break; }
        case 12: case 13: return one(`pop ${list(op, op & 0x100 ? 'pc' : '')}`);
        case 14: return one(`bkpt 0x${imm8.toString(16).padStart(4, '0')}`);
        case 15: if (!(op & 15)) { const t = ['nop', 'yield', 'wfe', 'wfi', 'sev'][(op >> 4) & 15]; if (t) return one(t); }
      }
      return undef;
    case 24: return one(`stmia ${d8}!, ${list(op)}`);
    case 25: return one(`ldmia ${d8}${op & (1 << ((op >> 8) & 7)) ? '' : '!'}, ${list(op)}`);
    case 26: case 27: {
      const c = (op >> 8) & 15;
      if (c === 14) return one(`udf #${imm8}`);
      if (c === 15) return one(`svc ${imm8}`);
      return br(`b${COND[c]}.n`, pc + 4 + ((imm8 << 24) >> 23));
    }
    case 28: return br('b.n', pc + 4 + ((op << 21) >> 20));
    case 30: {
      if ((op2 & 0xD000) === 0xD000) {
        const s = (op >> 10) & 1, i1 = ~((op2 >> 13) ^ s) & 1, i2 = ~((op2 >> 11) ^ s) & 1;
        const off = ((s ? -1 : 0) << 24) | (i1 << 23) | (i2 << 22) | ((op & 0x3FF) << 12) | ((op2 & 0x7FF) << 1);
        return Object.assign(br('bl', pc + 4 + off), { size: 4, call: true });
      }
      const two = text => ({ size: 4, text });
      const sys = op2 & 0xFF, sn = SYSREG[sys];
      if ((op & 0xFFF0) === 0xF380 && (op2 & 0xFF00) === 0x8800 && sn) return two(`msr ${sn}, ${R[op & 15]}`);
      if (op === 0xF3EF && (op2 & 0xF000) === 0x8000 && sn) return two(`mrs ${R[(op2 >> 8) & 15]}, ${sys === 0 ? 'CPSR' : sn}`);
      if (op === 0xF3BF && (op2 & 0xFF0F) === 0x8F0F) {
        const t = { 4: 'dsb', 5: 'dmb', 6: 'isb' }[(op2 >> 4) & 15];
        if (t) return two(`${t} sy`);
      }
      return undef;
    }
    default: return undef;
  }
}
