import hashlib
import os
import re
import shutil
import subprocess
import sys

SYSTEM = re.compile(r'^(libc|libm|libpthread|libdl|librt|libutil|libresolv)\.so(\.\d+)*$|^ld-musl-.*$|^ld-linux.*$')


def needed(readelf, path):
    out = subprocess.run([readelf, '-d', path], capture_output=True, text=True).stdout
    return re.findall(r'NEEDED.*\[(.*?)\]', out)


def find(dirs, name):
    for d in dirs:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return os.path.realpath(p)
    return None


def main():
    if len(sys.argv) < 4:
        print('usage: collect_engine_libs.py <target root> <output dir> <libmusicplayer.so> [more seed libs]')
        return 2
    root, out = sys.argv[1], sys.argv[2]
    seeds = sys.argv[3:]
    readelf = os.environ.get('READELF', 'readelf')
    dirs = [os.path.join(root, 'usr/lib'), os.path.join(root, 'lib'), os.path.join(root, 'usr/lib/hcn_application')]
    os.makedirs(out, exist_ok=True)

    queue, done, system, missing = [], {}, set(), set()
    for s in seeds:
        queue.append(s)
    while queue:
        name = queue.pop(0)
        if name in done:
            continue
        src = find(dirs, name)
        if not src:
            missing.add(name)
            continue
        dst = os.path.join(out, name)
        shutil.copy2(src, dst)
        done[name] = src
        for dep in needed(readelf, dst):
            if SYSTEM.match(dep):
                system.add(dep)
            elif dep not in done:
                queue.append(dep)

    print('collected %d libraries into %s:' % (len(done), out))
    total = 0
    for name in sorted(done):
        p = os.path.join(out, name)
        size = os.path.getsize(p)
        total += size
        md5 = hashlib.md5(open(p, 'rb').read()).hexdigest()
        print('  %-28s %9d  %s' % (name, size, md5))
    print('total %d bytes' % total)
    print('not collected (C library of the image, never ship these): %s' % ' '.join(sorted(system)))
    if missing:
        print('MISSING (not found under %s): %s' % (' and '.join(dirs), ' '.join(sorted(missing))))
        return 1
    return 0


sys.exit(main())
