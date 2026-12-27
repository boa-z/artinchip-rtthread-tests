#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build the D213 diagnostics in an isolated directory."""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BOARD = 'd213ecv-demo-v4-0'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', required=True, type=Path, help='RT-Thread checkout')
    parser.add_argument('--lvgl', required=True, type=Path, help='LVGL 9.6.1 source tree')
    parser.add_argument('--nand-write', action='store_true', help='enable manual erase/program on blocks 924..955')
    parser.add_argument('--out', type=Path, help='new output directory')
    parser.add_argument('-j', type=int, default=4)
    args = parser.parse_args()
    rtt = args.rtt.resolve()
    src = rtt / 'bsp' / 'artinchip' / BOARD
    tests = ROOT / 'boards' / BOARD
    lvgl = args.lvgl.resolve()
    version = (lvgl / 'include/lvgl/lv_version.h').read_text()
    for part, expected in [('MAJOR', 9), ('MINOR', 6), ('PATCH', 1)]:
        if not re.search(rf'(?m)^#define\s+LVGL_VERSION_{part}\s+{expected}\b', version):
            parser.error('expected LVGL v9.6.1')
    out = (args.out or ROOT / 'build' / ('nand' if args.nand_write else 'readonly')).resolve()
    if out.exists() or any(path in out.parents for path in (rtt, lvgl, tests)):
        parser.error('choose a new directory outside the source trees')
    out.mkdir(parents=True)
    for name in ['SConstruct', 'SConscript', 'rtconfig.py', 'rtconfig.h', 'link.lds']:
        shutil.copy(src / name, out)
    ignore = shutil.ignore_patterns('.git', '__pycache__', '*.o', '*.pyc')
    shutil.copytree(src / 'board', out / 'board', ignore=ignore)
    shutil.copytree(src.parent / 'libraries', out / 'libraries', ignore=ignore)
    app = out / 'applications'
    app.mkdir()
    for name in ['lv_conf.h', 'lv_port.c']:
        shutil.copy(src / 'applications' / name, app)
    for path in tests.glob('*.[ch]'):
        shutil.copy(path, app)
    (app / 'SConscript').write_text(
        "from building import *\n"
        "group = DefineGroup('Applications', Glob('*.c'), depend=[''], CPPPATH=[GetCurrentDir()])\n"
        "Return('group')\n")
    packages = out / 'packages'
    shutil.copytree(lvgl, packages / 'LVGL-latest', ignore=ignore)
    (packages / 'SConscript').write_text(
        "from building import *\nobjs = SConscript('LVGL-latest/SConscript')\nReturn('objs')\n")
    config = (tests / 'diagnostic.config').read_text()
    if args.nand_write:
        config = config.replace('CONFIG_BSP_W25N01GV_FIRST_BLOCK=0',
                                'CONFIG_BSP_W25N01GV_FIRST_BLOCK=924\nCONFIG_BSP_W25N01GV_LAST_BLOCK=955\nCONFIG_BSP_W25N01GV_WRITE=y')
    (out / '.config').write_text(config)
    env = dict(os.environ, RTT_ROOT=str(rtt))
    for option in ['--useconfig=.config', f'-j{args.j}']:
        subprocess.run(['scons', option], cwd=out, env=env, check=True)
    print(out / 'rtthread.bin')


if __name__ == '__main__':
    main()
