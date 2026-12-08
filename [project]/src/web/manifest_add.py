"""Add (or refresh) files in an existing data_manifest.txt without rebuilding all of it.

Usage: python web\\manifest_add.py <manifest> <data dir> <path relative to data dir>...
A path that is a folder adds every file under it. Lines for those files that are
already in the manifest are replaced; all other lines are kept as they were.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_manifest import file_hash  # noqa: E402


def main():
    man, data = sys.argv[1], sys.argv[2]
    new = {}
    for rel in sys.argv[3:]:
        p = os.path.join(data, rel)
        files = [p] if os.path.isfile(p) else [os.path.join(d, f) for d, _, fs in os.walk(p) for f in fs]
        for f in sorted(files):
            r = os.path.relpath(f, data).replace(os.sep, '/')
            new[r.lower()] = '%s\t%d\t%s' % (r, os.path.getsize(f), file_hash(f))
    lines = open(man, encoding='utf-8').read().splitlines()
    kept = [ln for ln in lines if ln.split('\t', 1)[0].lower() not in new]
    out = kept + [new[k] for k in sorted(new)]
    tmp = man + '.tmp'
    with open(tmp, 'w', encoding='utf-8', newline='\n') as fp:
        fp.write('\n'.join(out) + '\n')
    os.replace(tmp, man)
    print('%d lines kept, %d replaced, %d added -> %s' % (
        len(kept), len(lines) - len(kept), len(new) - (len(lines) - len(kept)), man))


if __name__ == '__main__':
    main()
