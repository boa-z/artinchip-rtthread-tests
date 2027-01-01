#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build a disposable peripheral test application and exercise both native BSPs in QEMU."""
import argparse
import os
from pathlib import Path
import select
import shutil
import subprocess
import tempfile
import time

from test_gpio import BOARDS, copy_board


def run_board(rtt, board, qemu, machine, out, can, alternate=False, adc_v2=False):
    copy_board(rtt, board, out)
    shutil.copyfile(Path(__file__).resolve().parents[1] / 'tests/io_native.c', out / 'applications/main.c')
    kconfig = out / 'Kconfig'
    kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
    config = out / '.config'
    buses = ['I2C0', 'I2C2' if board.startswith('d133') else 'I2C3', 'GT911', 'GPAI',
             'AUDIO', 'TSEN', 'PWM', 'CLOCK_TIMER', 'DMA_MEMCPY', 'SPI0', 'W25N01GV', 'SDMC1', 'GE']
    if can:
        buses.append('CAN0')
    if alternate:
        buses.remove('GPAI')
        buses.append('I2C1')
        buses.extend(f'UART{i}' for i in range(3, 8))
    keys = ['BSP_USING_' + name for name in buses]
    if adc_v2:
        keys.append('RT_USING_ADC_V2')
        # Set the loader clock in the disposable board copy, after QEMU reset.
        init = out / 'board/board.c'
        call = '    aic_clock_init();'
        if init.read_text().count(call) != 1:
            raise RuntimeError('missing board clock handoff')
        init.write_text(init.read_text().replace(
            call, '    aic_write32(AIC_CMU_BASE + 4, 0x88153100U);\n' + call))
    if not alternate:
        keys.extend(['BSP_SPI_RX_DMA', 'BSP_SPI_TX_DMA'])
    lines = config.read_text().splitlines()
    lines = [line for line in lines if not any(line.startswith(('# CONFIG_' + key + ' ', 'CONFIG_' + key + '='))
                                               for key in keys)]
    config.write_text('\n'.join(lines + ['CONFIG_' + key + '=y' for key in keys]) + '\n')
    env = dict(os.environ, RTT_ROOT=str(rtt))
    subprocess.run(['scons', '--pyconfig-silent'], cwd=out, env=env, check=True)
    selected = set(config.read_text().splitlines())
    missing = [key for key in keys if f'CONFIG_{key}=y' not in selected]
    if missing or (alternate and 'CONFIG_BSP_USING_GPAI=y' in selected):
        raise RuntimeError(f'Invalid pin selection or missing options {missing}')
    subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)

    with (out / 'sd.raw').open('wb') as card:
        card.truncate(64 << 20)
        card.seek(8 * 512)
        card.write(bytes(range(256)) * 16)
    cmd = [qemu, '-M', machine, '-display', 'none', '-monitor', 'none', '-serial', 'stdio',
           '-device', 'loader,file=rtthread.elf,cpu-num=0', '-device', 'w25n01gv,bus=qspi0',
           '-drive', 'if=none,format=raw,id=sd,file=sd.raw', '-device', 'sd-card,bus=sdmc1,drive=sd']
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
                if b'IO PASS' in log:
                    print(board, log.decode(errors='replace'), flush=True)
                    return
                if b'IO FAIL' in log and log.endswith(b'\n'):
                    break
            raise RuntimeError(f'{board}: {log.decode(errors="replace")}')
        finally:
            proc.kill()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', type=Path, required=True)
    parser.add_argument('--qemu-dir', type=Path, required=True)
    parser.add_argument('--can', action='store_true', help='Require a CAN model with read-to-clear interrupts')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        for board, (binary, machine) in BOARDS.items():
            qemu = args.qemu_dir.resolve() / binary
            run_board(args.rtt.resolve(), board, qemu, machine, Path(tmp) / board, args.can)
            if not args.can:
                run_board(args.rtt.resolve(), board, qemu, machine, Path(tmp) / (board + '-v2'),
                          False, adc_v2=True)
            if board.startswith('d133'):
                run_board(args.rtt.resolve(), board, qemu, machine, Path(tmp) / 'alternate', args.can, True)
