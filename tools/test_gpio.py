#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build a disposable GPIO test application and exercise both native BSPs in QEMU."""
import argparse
import os
from pathlib import Path
import select
import shutil
import subprocess
import tempfile
import time

BOARDS = {
    'd133cbs-qfn88-v1-2': ('qemu-system-riscv32', 'artinchip-d13x-demo88-nand'),
    'd213ecv-demo-v4-0': ('qemu-system-riscv64', 'artinchip-d21x-d213ecv-demo'),
}


def copy_board(rtt, board, out):
    source = rtt / 'bsp/artinchip'
    ignore = shutil.ignore_patterns('build', 'dist', '__pycache__', '.sconsign*', '*.elf', '*.bin', '*.map')
    shutil.copytree(source / board, out, ignore=ignore)
    shutil.copytree(source / 'libraries', out / 'libraries', ignore=ignore)
    if board == 'd133cbs-qfn88-v1-2':
        # The Demo88 model exposes 8 MiB. Limit only the test copy's heap.
        linker = out / 'link.lds'
        script = linker.read_text()
        if script.count('LENGTH = 0x01000000') != 1:
            raise ValueError('Unexpected D133CCS linker layout')
        linker.write_text(script.replace('LENGTH = 0x01000000', 'LENGTH = 0x00800000'))


def set_boot_clocks(out, int1, fra0=None, frac=0):
    """Emulate a loader handoff in a disposable QEMU board copy only."""
    init = out / 'board/board.c'
    call = '    aic_clock_init();'
    source = init.read_text()
    if source.count(call) != 1:
        raise RuntimeError('missing board clock handoff')
    writes = [(4, int1)]
    if fra0 is not None:
        writes += [(0x60, frac), (0x20, fra0)]
    setup = ''.join(f'    aic_write32(AIC_CMU_BASE + {reg:#x}, {value:#x}U);\n'
                    for reg, value in writes)
    init.write_text(source.replace(call, setup + call))


def run_board(rtt, board, qemu, machine, out, dm=False):
    copy_board(rtt, board, out)
    shutil.copyfile(Path(__file__).resolve().parents[1] / 'tests/gpio_native.c', out / 'applications/main.c')
    env = dict(os.environ, RTT_ROOT=str(rtt))
    if dm:
        kconfig = out / 'Kconfig'
        kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
        config = out / '.config'
        config.write_text(config.read_text().replace('# CONFIG_RT_USING_DM is not set', 'CONFIG_RT_USING_DM=y'))
        subprocess.run(['scons', '--pyconfig-silent'], cwd=out, env=env, check=True)
        if 'CONFIG_RT_USING_DM=y' not in config.read_text().splitlines():
            raise RuntimeError('GPIO test requires DM')
        with (out / 'board/rtthread.dts').open('a') as dts:
            dts.write('\n&gpio { test-gpios = <&gpio 1 6 16>, <&gpio 1 7 33>; };\n')
    subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
    cmd = [qemu, '-M', machine, '-display', 'none', '-monitor', 'none', '-serial', 'stdio',
           '-device', 'loader,file=rtthread.elf,cpu-num=0']
    with subprocess.Popen(cmd, cwd=out, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
        log = bytearray()
        deadline = time.monotonic() + 15
        try:
            while time.monotonic() < deadline:
                if not select.select([proc.stdout], [], [], 1)[0]:
                    continue
                chunk = os.read(proc.stdout.fileno(), 4096)
                if not chunk:
                    break
                log.extend(chunk)
                if b'GPIO PASS' in log:
                    print(board, 'DM' if dm else 'static', 'GPIO PASS', flush=True)
                    return
                if b'GPIO FAIL' in log and log.endswith(b'\n'):
                    break
            raise RuntimeError(f'{board}: {log.decode(errors="replace")}')
        finally:
            proc.kill()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', type=Path, required=True)
    parser.add_argument('--qemu-dir', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        for board, (binary, machine) in BOARDS.items():
            run_board(args.rtt.resolve(), board, args.qemu_dir.resolve() / binary, machine, Path(tmp) / board)
            run_board(args.rtt.resolve(), board, args.qemu_dir.resolve() / binary, machine,
                      Path(tmp) / (board + '-dm'), dm=True)
