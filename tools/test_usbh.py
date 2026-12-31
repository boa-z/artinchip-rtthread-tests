#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build a disposable high-speed USB storage test application and exercise both native BSPs in QEMU."""
import argparse
import os
from pathlib import Path
import select
import shutil
import struct
import subprocess
import tempfile
import time

from test_gpio import BOARDS, copy_board


def run_board(rtt, board, qemu, machine, out, index):
    copy_board(rtt, board, out)
    shutil.copyfile(Path(__file__).resolve().parents[1] / 'tests/usbh_native.c', out / 'applications/main.c')
    if index == 0:
        # The E907 model traps unaligned word loads in full newlib memcmp
        # when FatFs reads the BPB. Use the byte-safe nano implementation.
        with (out / 'rtconfig.py').open('a') as config:
            config.write("\nLFLAGS += ' --specs=nano.specs'\n")
    kconfig = out / 'Kconfig'
    kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
    config = out / '.config'
    keys = ['RT_USING_CHERRYUSB', 'RT_CHERRYUSB_HOST', 'RT_CHERRYUSB_HOST_EHCI_CUSTOM',
            'RT_CHERRYUSB_HOST_MSC', 'BSP_USING_USBH' + str(index)]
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

    # FAT16 superfloppy, two 64-sector FATs, 512 root entries, 1 KiB clusters.
    with (out / 'usb.raw').open('wb') as disk:
        disk.truncate(16 << 20)
        sector = bytearray(512)
        sector[:11] = b'\xeb\x3c\x90MSDOS5.0'
        struct.pack_into('<HBHBHHBHHHII', sector, 11, 512, 2, 1, 2, 512, 32768, 248, 64, 32, 2, 0, 0)
        sector[38] = 0x29
        sector[43:62] = b'NO NAME    FAT16   '
        sector[510:] = b'\x55\xaa'
        disk.write(sector)
        for start in (1, 65):
            disk.seek(start * 512)
            disk.write(struct.pack('<HHH', 0xfff8, 0xffff, 0xffff))
        disk.seek(129 * 512)
        disk.write(struct.pack('<11sB14xHI', b'AIC     BIN', 32, 2, 1024))
        disk.seek(161 * 512)
        disk.write(bytes(range(256)) * 4)
    cmd = [qemu, '-M', machine, '-display', 'none', '-monitor', 'none', '-serial', 'stdio',
           '-device', 'loader,file=rtthread.elf,cpu-num=0',
           '-drive', 'if=none,format=raw,id=disk,file=usb.raw,snapshot=on',
           '-device', f'usb-storage,bus=usb-bus.{index},port=1,drive=disk']
    if os.environ.get('AIC_USB_TRACE'):
        cmd += ['-trace', 'enable=usb_msd_*']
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
                if b'assertion failed' in log or b'[E/libcpu.trap]' in log:
                    break
                if b'USB PASS' in log and b'mount successfully' in log:
                    print(board, log.decode(errors='replace'), flush=True)
                    return
                if b'USB FAIL' in log and log.endswith(b'\n'):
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
            qemu = args.qemu_dir.resolve() / binary
            index = 0 if board.startswith('d133') else 1
            run_board(args.rtt.resolve(), board, qemu, machine, Path(tmp) / board, index)
