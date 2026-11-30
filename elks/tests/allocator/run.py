#!/usr/bin/env python3
"""Compile the allocator's actual core functions with host-only dependencies."""
import argparse, os, re, shlex, subprocess, tempfile
from pathlib import Path
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]

def function(source, name):
    # Remove comments/strings without changing offsets, then match balanced braces.
    clean = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"',
                   lambda m: ' ' * len(m[0]), source, flags=re.S)
    match = re.search(r'^([^\n;{}]*\b' + name + r'\s*\([^;{}]*\))\s*\{', clean, re.M)
    if not match:
        raise ValueError('Cannot find function ' + name)
    opening = clean.index('{', match.start())
    depth = 1
    end = opening + 1
    while depth:
        depth += (clean[end] == '{') - (clean[end] == '}')
        end += 1
    return source[match.start():end]

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--source', type=Path, default=ROOT/'elks/arch/i86/mm/malloc.c')
parser.add_argument('--reproducer-only', action='store_true')
parser.add_argument('--sanitize', action='store_true')
args = parser.parse_args()
source = args.source.read_text()
mm = (ROOT/'elks/include/linuxmt/mm.h').read_text()
structure = re.search(r'struct segment \{.*?typedef struct segment segment_s;', mm, re.S)[0]
flags = '\n'.join(re.findall(r'^#define SEG_FLAG_.*$', mm, re.M))
names = ['seg_split', 'seg_free_get', 'seg_merge', 'seg_alloc', 'seg_free',
         'seg_get', 'seg_put', 'seg_add', 'mm_init']
with tempfile.TemporaryDirectory(prefix='elks-allocator-') as tmp:
    tmp = Path(tmp)
    (tmp/'allocator-types.h').write_text(structure+'\n'+flags+'\n')
    generated = tmp/'allocator-core.h'
    generated.write_text('\n\n'.join(function(source, n) for n in names)+'\n')
    for mode in ['real', 'protected']:
        output = tmp/mode
        command = shlex.split(os.environ.get('CC', 'cc')) + [
            '-std=c99', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-I'+str(tmp), '-I'+str(ROOT/'elks/include'),
            str(HERE/'test.c'), str(ROOT/'elks/lib/list.c'), '-o', str(output)]
        if mode == 'protected':
            command += ['-DCONFIG_286_PMODE']
        if args.sanitize:
            command += ['-fsanitize=address,undefined', '-fno-omit-frame-pointer']
        subprocess.run(command, check=True)
        subprocess.run([str(output)] + (['--reproducer-only'] if args.reproducer_only else []), check=True)
