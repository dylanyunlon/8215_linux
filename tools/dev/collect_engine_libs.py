import hashlib
import os
import re
import shutil
import subprocess
import sys

NOT_AN_OWNER = {'skeleton-init-common', 'skeleton', 'lib_mw', 'musicplayer', 'hcn_application'}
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

    owner = {}
    seen = {}
    fl = os.environ.get('PKG_FILE_LIST')
    if fl and os.path.exists(fl):
        for line in open(fl, errors='replace'):
            line = line.strip()
            if ',' not in line:
                continue
            pkg, path = line.split(',', 1)
            path = path[2:] if path.startswith('./') else path
            pkgs = seen.setdefault(os.path.basename(path), [])
            if pkg not in pkgs:
                pkgs.append(pkg)
    for base, pkgs in seen.items():
        real = [x for x in pkgs if x not in NOT_AN_OWNER]
        owner[base] = real[0] if real else 'unknown(listed only under: %s)' % ','.join(pkgs)
    ours = re.compile(r'^(libmusicplayer|libhcn_music[a-z_]*)\.so$')
    with open(os.path.join(out, 'REQUIRES.txt'), 'w') as rf:
        for name in sorted(done):
            if ours.match(name):
                continue
            p = os.path.join(out, name)
            md5 = hashlib.md5(open(p, 'rb').read()).hexdigest()
            rf.write('%s %d %s %s\n' % (name, os.path.getsize(p), md5, owner.get(name, 'unknown')))
    cfg = os.environ.get('BR2_CONFIG')
    if cfg and os.path.exists(cfg):
        feat = {}
        for line in open(cfg, errors='replace'):
            m = re.match(r'^BR2_PACKAGE_FFMPEG_(DECODERS|DEMUXERS|PARSERS)="(.*)"$', line.strip())
            if m:
                feat[m.group(1).lower()] = m.group(2)
        if feat:
            with open(os.path.join(out, 'FFMPEG.txt'), 'w') as ff:
                for k in ('decoders', 'demuxers', 'parsers'):
                    if k in feat:
                        ff.write('%s: %s\n' % (k, feat[k]))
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
