"""Brings "[Section] Key" mentions in the documents in line with src/modern/inilayout.c's table.
python tools/ini_doc_sections.py FILE..."""
import os, re, sys
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'modern', 'inilayout.c'), encoding='utf-8').read()
sec = {m[1]: m[0] for m in re.findall(r'\{"(\w+)",\s*"(\w+)",\s*"[^"]*"', src)}
for f in sys.argv[1:]:
    s = open(f, encoding='utf-8', newline='').read()
    t = re.sub(r'\[(Modern|Graphics|Sound|Fixes|Restored|VR)\](`? `?)(\w+)', lambda m: '[%s]%s%s' % (sec.get(m[3], m[1]), m[2], m[3]), s)
    if t != s:
        open(f, 'w', encoding='utf-8', newline='').write(t)
        print(f, sum(a != b for a, b in zip(s.split('\n'), t.split('\n'))), 'lines')
