#!/usr/bin/env python3
"""Mega-Batch 2 reversible codegen lowering: C2 (ARM VMX + leaf locals) & C4 (direct calls).

Idempotent and strictly reversible: asserts canonical(transformed) == original for
every generated translation unit before writing. Called at the end of prepare_switch_codegen.py.
"""
from pathlib import Path
import hashlib
import json
import re

ROOT = Path(__file__).resolve().parents[1]
GEN = ROOT / 'app/generated/default'
BACKUP = ROOT / 'out/mega-batch-2/backup/generated'
REPORT = ROOT / 'out/mega-batch-2/codegen_mega2_report.json'

REG = r'(?:r\d+|f\d+|v\d+|cr\d|xer|lr|ctr)'
FUN_RE = re.compile(r'DEFINE_REX_FUNC\((\w+)\) \{[\s\S]*?(?=\nDEFINE_REX_FUNC|\Z)')
BLOCK_RE = re.compile(
    r'\n/\* M2 leaf (?:declarations|commit) begin \*/[\s\S]*?/\* M2 leaf (?:declarations|commit) end \*/\n'
)
LEFT_RE = re.compile(
    r'\tfor \(size_t i = 0; i < \(16 - \(ea & 0xF\)\); i\+\+\)\r?\n\t\tREX_STORE_U8\(ea \+ i, ctx\.(v\d+)\.u8\[15 - i\]\);'
)
RIGHT_RE = re.compile(
    r'\tfor \(size_t i = 0; i < \(ea & 0xF\); i\+\+\)\r?\n\t\tREX_STORE_U8\(ea - i - 1, ctx\.(v\d+)\.u8\[i\]\);'
)
DIRECT_CALL_OUT_RE = re.compile(r'\bM2_DIRECT_CALL\((sub_[0-9A-Fa-f]{8}), ctx, base\);')
SUB_CALL_RE = re.compile(r'\b(sub_[0-9A-Fa-f]{8})\(ctx, base\);')

BSWAP_SUFFIX = ', simde_mm_load_si128((simde__m128i*)VectorMaskL))'


def collect_protected_hooks() -> set[str]:
    hooks: set[str] = set()
    scan_dirs = [ROOT / 'app/src']
    extra_files = list((ROOT / 'tools').glob('prepare_switch_codegen*.py'))
    for base in scan_dirs:
        for p in base.rglob('*'):
            if p.suffix in ('.cpp', '.c', '.h', '.inc'):
                txt = p.read_text(encoding='utf-8', errors='replace')
                hooks.update(re.findall(r'\bsub_[0-9A-Fa-f]{8}\b', txt))
    for p in extra_files:
        if p.name == 'prepare_switch_codegen_mega2.py':
            continue
        txt = p.read_text(encoding='utf-8', errors='replace')
        hooks.update(re.findall(r'\bsub_[0-9A-Fa-f]{8}\b', txt))
    return hooks


def find_matching_paren(s: str, open_idx: int) -> int:
    depth = 1
    i = open_idx + 1
    n = len(s)
    while i < n:
        c = s[i]
        if c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def replace_call_bswap(s: str) -> tuple[str, int]:
    total = 0
    while True:
        changed = 0
        out = []
        pos = 0
        marker = 'simde_mm_shuffle_epi8('
        while True:
            idx = s.find(marker, pos)
            if idx < 0:
                out.append(s[pos:])
                break
            open_idx = idx + len(marker) - 1
            close_idx = find_matching_paren(s, open_idx)
            if close_idx < 0:
                out.append(s[pos : idx + len(marker)])
                pos = idx + len(marker)
                continue
            call_str = s[idx : close_idx + 1]
            if call_str.endswith(BSWAP_SUFFIX):
                inner = s[open_idx + 1 : close_idx + 1 - len(BSWAP_SUFFIX)]
                # Only replace if inner contains no remaining simde_mm_shuffle_epi8(..., VectorMaskL))
                # OR handle inner on outer pass; replacing here and looping handles nesting cleanly.
                out.append(s[pos:idx])
                out.append(f'M2_VMX_BSWAP128({inner})')
                pos = close_idx + 1
                changed += 1
            else:
                out.append(s[pos : idx + len(marker)])
                pos = idx + len(marker)
        s = ''.join(out)
        total += changed
        if changed == 0:
            break
    return s, total


def restore_call_bswap(s: str) -> str:
    marker = 'M2_VMX_BSWAP128('
    while True:
        changed = False
        out = []
        pos = 0
        while True:
            idx = s.find(marker, pos)
            if idx < 0:
                out.append(s[pos:])
                break
            open_idx = idx + len(marker) - 1
            close_idx = find_matching_paren(s, open_idx)
            if close_idx < 0:
                out.append(s[pos : idx + len(marker)])
                pos = idx + len(marker)
                continue
            inner = s[open_idx + 1 : close_idx]
            out.append(s[pos:idx])
            out.append(f'simde_mm_shuffle_epi8({inner}{BSWAP_SUFFIX}')
            pos = close_idx + 1
            changed = True
        s = ''.join(out)
        if not changed:
            break
    return s


def canonical(text: str, nl: str = '\n') -> str:
    text = BLOCK_RE.sub('', text)
    text = re.sub(r'\bm2_leaf_(' + REG + r')\b', r'ctx.\1', text)
    text = re.sub(
        r'\tM2_VMX_STORE_LEFT\(base, ea, ctx\.(v\d+)\.u8\);',
        lambda m: f'\tfor (size_t i = 0; i < (16 - (ea & 0xF)); i++){nl}\t\tREX_STORE_U8(ea + i, ctx.{m[1]}.u8[15 - i]);',
        text,
    )
    text = re.sub(
        r'\tM2_VMX_STORE_RIGHT\(base, ea, ctx\.(v\d+)\.u8\);',
        lambda m: f'\tfor (size_t i = 0; i < (ea & 0xF); i++){nl}\t\tREX_STORE_U8(ea - i - 1, ctx.{m[1]}.u8[i]);',
        text,
    )
    text = restore_call_bswap(text)
    text = DIRECT_CALL_OUT_RE.sub(lambda m: f'{m[1]}(ctx, base);', text)
    return text


def eligible_leaf(name: str, text: str, protected: set[str]) -> bool:
    if not name.startswith('sub_') or name in protected:
        return False
    body = text[text.index('{') + 1 : text.rindex('}')]
    forbidden = (
        '(ctx, base)',
        'M2_DIRECT_CALL(',
        'REX_CALL',
        '_LOCK',
        'REX_MM_',
        'setjmp',
        'longjmp',
        'throw',
        'REX_FATAL',
        'REX_ERROR',
        'ctx.reserved',
        'MERCENARIES2_EMULATOR_GUARDS',
        'ppc_trap',
    )
    if any(tok in body for tok in forbidden):
        return False
    if re.search(r'\bctx\b(?!\.)', body):
        return False
    fields = set(re.findall(r'ctx\.(\w+)', body))
    if any(not re.fullmatch(REG, x) and x != 'fpscr' for x in fields):
        return False
    ret_lines = len(re.findall(r'(?m)^[\t ]*return;', body))
    all_rets = len(re.findall(r'\breturn\s*;', body))
    if ret_lines == 0 or ret_lines != all_rets or re.search(r'\breturn\s+(?!;)', body):
        return False
    return len(re.findall(r'ctx\.', body)) >= 40


def transform_func(text: str, protected: set[str], declared: set[str], defined_earlier: set[str], nl: str) -> tuple[str, dict]:
    text = canonical(text, nl)
    name = re.match(r'DEFINE_REX_FUNC\((\w+)\)', text)[1]
    original = text

    text, nbswap = replace_call_bswap(text)
    text, nleft = LEFT_RE.subn(lambda m: f'\tM2_VMX_STORE_LEFT(base, ea, ctx.{m[1]}.u8);', text)
    text, nright = RIGHT_RE.subn(lambda m: f'\tM2_VMX_STORE_RIGHT(base, ea, ctx.{m[1]}.u8);', text)

    ndirect = 0
    nskipped_undecl = 0

    def direct_sub(m: re.Match) -> str:
        nonlocal ndirect, nskipped_undecl
        callee = m.group(1)
        if callee in protected:
            return m.group(0)
        if callee not in declared and callee not in defined_earlier:
            nskipped_undecl += 1
            return m.group(0)
        ndirect += 1
        return f'M2_DIRECT_CALL({callee}, ctx, base);'

    text = SUB_CALL_RE.sub(direct_sub, text)

    cached = eligible_leaf(name, original, protected)
    regs = []
    if cached:
        regs = sorted(set(re.findall(r'ctx\.(' + REG + r')\b', text)))
        text = re.sub(r'ctx\.(' + REG + r')\b', lambda m: 'm2_leaf_' + m[1], text)
        decl = (
            '\n/* M2 leaf declarations begin */\n'
            '#if defined(MERCENARIES2_LEAF_LOCALS) && MERCENARIES2_LEAF_LOCALS\n'
            + ''.join(f'\tauto m2_leaf_{r} = ctx.{r};\n' for r in regs)
            + '#else\n'
            + ''.join(f'\tauto& m2_leaf_{r} = ctx.{r};\n' for r in regs)
            + '#endif\n/* M2 leaf declarations end */\n'
        )
        opening = text.index('{')
        text = text[: opening + 1] + decl + text[opening + 1 :]
        commit = (
            '\n/* M2 leaf commit begin */\n'
            '#if defined(MERCENARIES2_LEAF_LOCALS) && MERCENARIES2_LEAF_LOCALS\n'
            + ''.join(f'\tctx.{r} = m2_leaf_{r};\n' for r in regs)
            + '#endif\n/* M2 leaf commit end */\n'
        )
        text = re.sub(r'(?m)^[\t ]*return;', lambda m: commit + m[0], text)
        assert text.count('/* M2 leaf commit begin */') == len(re.findall(r'\breturn\s*;', original)), name

    assert canonical(text, nl) == original, f'Non-reversible lowering in {name}'
    return text, {
        'name': name,
        'leaf': cached,
        'regs': len(regs),
        'bswap': nbswap,
        'left': nleft,
        'right': nright,
        'direct': ndirect,
        'skipped_undecl': nskipped_undecl,
    }


def patch_pch() -> None:
    pch = GEN / 'mercenaries2_pch.h'
    raw = pch.read_bytes()
    s = raw.decode('utf-8', errors='surrogateescape')
    BACKUP.mkdir(parents=True, exist_ok=True)
    b = BACKUP / 'mercenaries2_pch.h'
    if not b.exists():
        b.write_bytes(raw)

    nl = '\r\n' if '\r\n' in s else '\n'
    marker = '/* M2 Mega-Batch 2 codegen macros begin */'
    block = (
        f'{marker}{nl}'
        f'#include "../../src/arm_vmx_helpers.h"{nl}'
        f'#if defined(MERCENARIES2_DIRECT_CALLS) && MERCENARIES2_DIRECT_CALLS{nl}'
        f'#define M2_DIRECT_CALL(fn, ctx, base) __imp__##fn(ctx, base){nl}'
        f'#else{nl}'
        f'#define M2_DIRECT_CALL(fn, ctx, base) fn(ctx, base){nl}'
        f'#endif{nl}'
        f'/* M2 Mega-Batch 2 codegen macros end */{nl}'
    )
    if marker in s:
        s2 = re.sub(
            r'/\* M2 Mega-Batch 2 codegen macros begin \*/[\s\S]*?/\* M2 Mega-Batch 2 codegen macros end \*/\r?\n',
            block,
            s,
        )
    else:
        anchor = f'//============================================================================={nl}// Function Prologue'
        assert s.count(anchor) == 1, 'Expected prologue anchor in mercenaries2_pch.h'
        s2 = s.replace(anchor, block + nl + anchor, 1)
    if s2 != s:
        pch.write_bytes(s2.encode('utf-8', errors='surrogateescape'))
        print('Updated mercenaries2_pch.h with M2_VMX + M2_DIRECT_CALL macros')


def prepare() -> None:
    protected = collect_protected_hooks()
    patch_pch()
    totals = {
        'protected_hooks': sorted(protected),
        'files_total': 0,
        'files_changed': 0,
        'functions_total': 0,
        'leaf_functions': 0,
        'bswap_sites': 0,
        'left_sites': 0,
        'right_sites': 0,
        'direct_calls': 0,
        'skipped_undecl': 0,
    }
    for p in sorted(GEN.glob('mercenaries2_recomp.*.cpp')):
        raw = p.read_bytes()
        s = raw.decode('utf-8', errors='surrogateescape')
        file_nl = '\r\n' if '\r\n' in s else '\n'
        m_inc = re.search(r'#include "(mercenaries2_funcs\.\d+\.h)"', s)
        declared: set[str] = set()
        if m_inc and (GEN / m_inc.group(1)).is_file():
            fh = (GEN / m_inc.group(1)).read_text(encoding='utf-8', errors='replace')
            declared.update(re.findall(r'DECLARE_REX_FUNC\((sub_[0-9A-Fa-f]{8})\)', fh))
        defined_earlier: set[str] = set()

        def one(m: re.Match) -> str:
            t, r = transform_func(m.group(0), protected, declared, defined_earlier, file_nl)
            defined_earlier.add(r['name'])
            totals['functions_total'] += 1
            if r['leaf']:
                totals['leaf_functions'] += 1
            totals['bswap_sites'] += r['bswap']
            totals['left_sites'] += r['left']
            totals['right_sites'] += r['right']
            totals['direct_calls'] += r['direct']
            totals['skipped_undecl'] += r['skipped_undecl']
            return t

        t = FUN_RE.sub(one, s)
        totals['files_total'] += 1
        if t != s:
            b = BACKUP / p.name
            if not b.exists():
                b.write_bytes(raw)
            p.write_bytes(t.encode('utf-8', errors='surrogateescape'))
            totals['files_changed'] += 1

    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(json.dumps(totals, indent=2) + '\n', encoding='utf-8')
    print('Mega-Batch 2 codegen lowering PASS:', json.dumps({k: v for k, v in totals.items() if k != 'protected_hooks'}))


if __name__ == '__main__':
    prepare()
