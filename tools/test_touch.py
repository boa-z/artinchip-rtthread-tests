#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Exercise OFW I2C controller and GT911 client probing with QMP touch reports."""
import argparse
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile

from test_gpio import BOARDS, copy_board
from test_lvds import console, qmp


def contact(slot, kind, axis='x', value=0):
    return {'type': 'mtt', 'data': {'type': kind, 'slot': slot, 'axis': axis,
                                    'tracking-id': -1 if kind == 'end' else slot, 'value': value}}


def position(slot, value):
    return [contact(slot, 'data', axis, value) for axis in ('x', 'y')]


def exercise(out, qemu, machine, expected):
    host, guest = socket.socketpair()
    with host, guest:
        cmd = [qemu, '-M', machine, '-display', 'none', '-monitor', 'none', '-qmp', 'stdio',
               '-device', 'loader,file=rtthread.elf,cpu-num=0',
               '-chardev', f'socket,id=uart,fd={guest.fileno()}', '-serial', 'chardev:uart']
        with subprocess.Popen(cmd, cwd=out, pass_fds=(guest.fileno(),), stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, bufsize=0) as proc:
            guest.close()
            try:
                qmp(proc, 'qmp_capabilities')
                console(host, b'TOUCH ' + expected)
                if expected.startswith(b'skipped '):
                    return
                for events in ([contact(2, 'begin'), *position(2, 8192)],
                               [contact(0, 'begin'), *position(0, 4096), *position(2, 16384)],
                               [contact(2, 'end')], position(0, 24576), [contact(0, 'end')]):
                    qmp(proc, 'input-send-event', events=events)
                console(host, b'TOUCH events PASS')
            finally:
                proc.kill()


def run_board(rtt, board, qemu, machine, out):
    copy_board(rtt, board, out)
    shutil.copyfile(Path(__file__).resolve().parents[1] / 'tests/touch_native.c', out / 'applications/main.c')
    kconfig = out / 'Kconfig'
    kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
    port = 2 if board.startswith('d133') else 3
    keys = ['RT_USING_DM', 'BSP_USING_I2C0', f'BSP_USING_I2C{port}', 'BSP_USING_GT911']
    config = out / '.config'
    lines = [line for line in config.read_text().splitlines()
             if not any(line.startswith((f'# CONFIG_{key} ', f'CONFIG_{key}=')) for key in keys)]
    config.write_text('\n'.join(lines + [f'CONFIG_{key}=y' for key in keys]) + '\n')
    env = dict(os.environ, RTT_ROOT=str(rtt))
    subprocess.run(['scons', '--pyconfig-silent'], cwd=out, env=env, check=True)
    selected = set(config.read_text().splitlines())
    missing = [key for key in keys if f'CONFIG_{key}=y' not in selected]
    if missing:
        raise RuntimeError(f'Missing options {missing}')
    dts = out / 'board/rtthread.dts'
    original = dts.read_text()
    if original.count('touchscreen@5d') != 1 or original.count('reg = <0x5d>;') != 1:
        raise RuntimeError('Expected one GT911 at address 0x5d')
    alternate = original.replace('touchscreen@5d', 'touchscreen@14').replace('reg = <0x5d>', 'reg = <0x14>')
    alternate += f'\n&i2c{port} {{ clock-frequency = <333333>; }};\n'
    alternate += '&i2c0 { reg = <0x19220000 0x80>; };\n'
    disabled = original + f'\n&i2c{port} {{ touchscreen@5d {{ status = "disabled"; }}; }};\n'
    # Select an in-range alias that belongs to another physical controller.
    other = 3 if port == 2 else 2
    wrong_alias = original.replace('i2c0 = &i2c0;', f'i2c{other} = &i2c0;')
    invalid_rate = original + '\n&i2c0 { clock-frequency = <199>; };\n'
    missing_reg = original.replace('touchscreen@5d', 'touchscreen').replace('reg = <0x5d>;', '')
    oversized = original.replace('touchscreen@5d', 'touchscreen@1005d').replace('reg = <0x5d>', 'reg = <0x1005d>')
    for name, tree, expected in [
        ('default', original, b'ready 5d 100000 100000 i2c0=1'),
        ('alternate', alternate, b'ready 14 333333 328767 i2c0=0'),
        ('wrong alias', wrong_alias, b'ready 5d 100000 100000 i2c0=0'),
        ('invalid rate', invalid_rate, b'ready 5d 100000 100000 i2c0=0'),
        ('disabled panel', disabled, b'skipped disabled PASS'),
        ('missing reg', missing_reg, b'skipped missing PASS'),
        ('oversized reg', oversized, b'skipped oversized PASS'),
    ]:
        dts.write_text(tree)
        subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
        exercise(out, qemu, machine, expected)
        print(board, 'I2C GT911', name, 'PASS', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', type=Path, required=True)
    parser.add_argument('--qemu-dir', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        for board, (binary, machine) in BOARDS.items():
            run_board(args.rtt.resolve(), board, args.qemu_dir.resolve() / binary, machine, Path(tmp) / board)
