#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Exercise seven interrupt-driven UARTs, an RTC alarm and watchdog reset in QEMU."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile

from test_gpio import BOARDS, copy_board


def build(rtt, board, out, v2, dma, pic):
    copy_board(rtt, board, out)
    shutil.copyfile(Path(__file__).resolve().parents[1] / 'tests/peripherals.c', out / 'applications/main.c')
    kconfig = out / 'Kconfig'
    kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
    config = out / '.config'
    lines = config.read_text()
    if v2:
        lines = lines.replace('CONFIG_RT_USING_SERIAL_V1=y', '# CONFIG_RT_USING_SERIAL_V1 is not set')
        lines = lines.replace('# CONFIG_RT_USING_SERIAL_V2 is not set', 'CONFIG_RT_USING_SERIAL_V2=y')
    if pic:
        lines = lines.replace('# CONFIG_RT_USING_DM is not set', 'CONFIG_RT_USING_DM=y')
    if dma:
        lines += '\nCONFIG_BSP_UART_DMA=y\nCONFIG_BSP_USING_DMA_MEMCPY=y\n'
    for key in [f'BSP_USING_UART{i}' for i in range(1, 8)] + ['RT_USING_ALARM']:
        lines = lines.replace(f'# CONFIG_{key} is not set', f'CONFIG_{key}=y')
    config.write_text(lines + '\nCONFIG_RT_ALARM_STACK_SIZE=2048\nCONFIG_RT_ALARM_PRIORITY=10\n')
    for option in ['--pyconfig-silent', '-j4']:
        subprocess.run(['scons', option], cwd=out, env=dict(os.environ, RTT_ROOT=str(rtt)), check=True)
    if pic != ("CONFIG_RT_USING_DM=y" in config.read_text().splitlines()):
        raise RuntimeError("wrong interrupt controller configuration")
    if dma and 'CONFIG_BSP_UART_DMA=y' not in config.read_text().splitlines():
        raise RuntimeError('UART DMA disabled')
    if f'CONFIG_RT_USING_SERIAL_V{2 if v2 else 1}=y' not in config.read_text().splitlines():
        raise RuntimeError('wrong serial API')


def exercise(out, binary, machine, v2, dma):
    cmd = [binary, '-M', machine, '-display', 'none', '-monitor', 'none', '-serial', 'file:console.log', '-qmp', 'stdio',
           '-device', 'loader,file=rtthread.elf,cpu-num=0', '-icount', 'shift=6,sleep=off', '-no-reboot']
    with ExitStack() as stack:
        ports = []
        descriptors = []
        for index in range(1, 8):
            host, guest = socket.socketpair()
            stack.enter_context(host)
            stack.enter_context(guest)
            host.settimeout(5)
            ports.append(host)
            descriptors.append(guest.fileno())
            cmd.extend(['-chardev', f'socket,id=u{index},fd={guest.fileno()}', '-serial', f'chardev:u{index}'])
        proc = stack.enter_context(subprocess.Popen(cmd, cwd=out, pass_fds=descriptors,
                                                    stdin=subprocess.PIPE, stdout=subprocess.PIPE))
        stack.callback(proc.kill)
        proc.stdin.write(b'{"execute":"qmp_capabilities"}\n')
        proc.stdin.flush()
        for index in list(range(len(ports))) + ([0] * 4 if dma else []):
            port = ports[index]
            request = bytes([ord('A') + index * 2])
            if v2:
                request += bytes(range(192)) + request
            data = bytearray()
            while len(data) < len(request):
                chunk = port.recv(len(request) - len(data))
                if not chunk:
                    break
                data.extend(chunk)
            if data != request:
                raise RuntimeError(f'Unexpected UART{index + 1} output')
            port.sendall(bytes([request[0] + 1]) + (bytes(range(48)) if v2 else b''))
            if v2:
                if port.recv(1) != request[:1]:
                    raise RuntimeError('reopen TX failed')
                port.sendall(bytes([request[0] + 1]))
        try:
            proc.wait(timeout=45)
        finally:
            log = (out / 'console.log').read_text(errors='replace')
            print(out.name, log, flush=True)
        events = [json.loads(line) for line in proc.stdout]
        reset = any(event.get('event') == 'WATCHDOG' and event['data']['action'] == 'reset'
                    for event in events)
        if proc.returncode or not reset or 'FAIL' in log or not all(
                marker in log for marker in ('UART PASS', 'RTC PASS', 'WDT armed')):
            raise RuntimeError(f'{out.name}: expected watchdog reset after peripheral checks: {events}')
        print(out.name, 'WDT reset PASS', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', type=Path, required=True)
    parser.add_argument('--qemu-dir', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        for board, (binary, machine) in BOARDS.items():
            for v2, dma, pic in ((True, True, True), (True, True, False),
                                 (True, False, False), (False, False, False)):
                suffix = '-pic-dma' if pic else '-dma' if dma else '-v2' if v2 else '-v1'
                out = Path(tmp) / (board + suffix)
                build(args.rtt.resolve(), board, out, v2, dma, pic)
                try:
                    exercise(out, args.qemu_dir.resolve() / binary, machine, v2, dma)
                except Exception:
                    if (out / 'console.log').exists():
                        print((out / 'console.log').read_text(errors='replace'))
                    raise
