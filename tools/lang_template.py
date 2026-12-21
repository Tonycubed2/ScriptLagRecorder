#!/usr/bin/env python3
"""Makes lang/template.txt from every tr("...") and tf("...") in src/, and brings existing lang/<code>.txt files up to
date (new texts added with an empty tr "", translations kept, texts no longer used moved to the end as comments).
Run from the repository root:  python3 tools/lang_template.py"""
import re, os, glob, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CALL = re.compile(r'\b(tr|tf|Id)\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)')
LIT = re.compile(r'"((?:[^"\\]|\\.)*)"')

def unescape(s):
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c == '\\' and i + 1 < len(s):
            n = s[i + 1]; out.append({'n': '\n', 't': '\t'}.get(n, n)); i += 2; continue
        out.append(c); i += 1
    return ''.join(out)

def escape(s):
    return s.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t')

def texts():
    seen, out = set(), []
    for path in sorted(glob.glob(os.path.join(ROOT, 'src', '*.cpp')) + glob.glob(os.path.join(ROOT, 'src', '*.h'))):
        if os.path.basename(path) in ('Lang.h', 'Lang.cpp', 'SKSEMenuFramework.h'): continue
        src = open(path, encoding='utf-8').read()
        for m in CALL.finditer(src):
            en = ''.join(unescape(x) for x in LIT.findall(m.group(2)))
            if en in seen: continue
            seen.add(en)
            line = src.count('\n', 0, m.start()) + 1
            out.append((en, f'{os.path.basename(path)}:{line}' + ('  (keep the {} fields as they are, in this order)' if '{' in en else '')))
    return out

def parse(path):
    name, pairs, en = '', {}, None
    for raw in open(path, encoding='utf-8-sig'):
        line = raw.strip()
        if not line or line.startswith('#'): continue
        key, _, rest = line.partition(' ')
        m = LIT.search(rest)
        if not m: continue
        val = unescape(m.group(1))
        if key == 'language': name = val
        elif key == 'en': en = val
        elif key == 'tr' and en is not None: pairs[en] = val; en = None
    return name, pairs

HEAD = ('# Script and DLL Lag Recorder: interface translation.\n'
        '# Copy this file to <code>.txt in the same folder (ru.txt, de.txt...), put the language name on the language line,\n'
        '# and fill in each tr "" line with the translation of the en line above it. Leave tr "" empty to keep the English.\n'
        '# Escapes: \\n new line, \\" quote, \\\\ backslash. Texts with {} fields: keep every field ({}, {:.1f}...) as it is,\n'
        '# in the same order, or the English is shown for that text. Choose the language in the F1 menu (Lag page).\n'
        '# Send the file to tonycubed2 on the Nexus page, or as a pull request on github.com/Tonycubed2/scriptlagrecorder.\n\n')

def write(path, name, items, old):
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(f'language "{escape(name)}"\n\n' + HEAD)
        for en, where in items:
            f.write(f'# {where}\nen "{escape(en)}"\ntr "{escape(old.get(en, ""))}"\n\n')
        gone = [en for en in old if en not in {e for e, _ in items}]
        if gone:
            f.write('# ---- no longer used by the mod (kept for reference) ----\n')
            for en in gone: f.write(f'# en "{escape(en)}"\n# tr "{escape(old[en])}"\n')

items = texts()
write(os.path.join(ROOT, 'lang', 'template.txt'), '', items, {})
for p in glob.glob(os.path.join(ROOT, 'lang', '*.txt')):
    if os.path.basename(p) == 'template.txt': continue
    name, old = parse(p); write(p, name, items, old)
print(len(items), 'texts')
