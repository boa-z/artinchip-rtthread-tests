#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build a disposable LVDS scanout test application and exercise both native BSPs in QEMU."""
import argparse
import json
import os
from pathlib import Path
import select
import shutil
import socket
import subprocess
import tempfile
import time

from test_gpio import BOARDS, copy_board, set_boot_clocks


def run_board(rtt, board, qemu, machine, out, index):
    copy_board(rtt, board, out)
    shutil.copyfile(Path(__file__).resolve().parents[1] / 'tests/lvds_native.c', out / 'applications/main.c')
    kconfig = out / 'Kconfig'
    kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
    # A 984 MHz PLL_INT1 needs a divide-by-five GE and DE clock.
    set_boot_clocks(out, 0x88152800)
    config = out / '.config'
    keys = ['BSP_USING_GE', 'BSP_LCD_DOUBLE_BUFFER', 'BSP_USING_LVDS' + str(index)]
    lines = config.read_text().splitlines()
    lines = [line for line in lines if not any(line.startswith(('# CONFIG_' + key + ' ', 'CONFIG_' + key + '='))
                                               for key in keys)]
    config.write_text('\n'.join(lines + ['CONFIG_' + key + '=y' for key in keys]) + '\n')
    env = dict(os.environ, RTT_ROOT=str(rtt))
    subprocess.run(['scons', '--pyconfig-silent'], cwd=out, env=env, check=True)
    selected = set(config.read_text().splitlines())
    missing = [key for key in keys if f'CONFIG_{key}=y' not in selected]
    if missing:
        raise RuntimeError(f'Missing options {missing}')
    subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)

    cmd = [qemu, '-M', machine, '-display', 'none', '-monitor', 'none', '-qmp', 'stdio',
           '-device', 'loader,file=rtthread.elf,cpu-num=0']
    host, guest = socket.socketpair()
    with host, guest:
        cmd += ['-chardev', f'socket,id=uart,fd={guest.fileno()}', '-serial', 'chardev:uart']
        with subprocess.Popen(cmd, cwd=out, pass_fds=(guest.fileno(),), stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, bufsize=0) as proc:
            guest.close()
            try:
                qmp(proc, 'qmp_capabilities')
                console(host, b'FRONT READY')
                check_frame(proc, out, b'\xff\0\0' * 1024)
                host.sendall(b'flip\r')
                console(host, b'BACK READY')
                check_frame(proc, out, b'\0\xff\0' * 512 + b'\0\0\xff' * 512)
                print(board, 'LVDS two full frames PASS', flush=True)
            finally:
                proc.kill()


def console(port, marker):
    data = bytearray()
    deadline = time.monotonic() + 10
    while marker not in data:
        port.settimeout(max(0.01, deadline - time.monotonic()))
        chunk = port.recv(4096)
        data.extend(chunk)
        if not chunk or b'FAIL' in data or time.monotonic() > deadline:
            raise RuntimeError(data.decode(errors='replace'))


def qmp(proc, command, **args):
    proc.stdin.write(json.dumps({'execute': command, 'arguments': args}).encode() + b'\n')
    while select.select([proc.stdout], [], [], 5)[0]:
        answer = json.loads(proc.stdout.readline())
        if 'return' in answer:
            return
        if 'error' in answer:
            raise RuntimeError(answer)
    raise TimeoutError(command)


def check_frame(proc, out, row):
    expected = b'P6\n1024 600\n255\n' + row * 600
    for _ in range(10):
        qmp(proc, 'screendump', filename='frame.ppm')
        frame = (out / 'frame.ppm').read_bytes()
        if frame == expected:
            return
        time.sleep(0.05)
    raise RuntimeError(f'Unexpected scanout: {len(frame)} bytes, first bytes {frame[:32]!r}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', type=Path, required=True)
    parser.add_argument('--qemu-dir', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        for board, (binary, machine) in BOARDS.items():
            qemu = args.qemu_dir.resolve() / binary
            index = 0 if board.startswith('d133') else 1
            run_board(args.rtt.resolve(), board, qemu, machine, Path(tmp) / board, index)
