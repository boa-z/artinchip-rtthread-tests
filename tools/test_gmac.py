#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Exercise the RMII port with isolated QEMU socket pairs, never a host NIC."""
import argparse
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import time

from test_gpio import BOARDS, copy_board, set_boot_clocks


def build(rtt, board, out, pll):
    copy_board(rtt, board, out)
    kconfig = out / 'Kconfig'
    kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
    if pll is not None:
        set_boot_clocks(out, pll)
    # The model forwards network traffic even with the wrong divider.
    (out / 'applications/main.c').write_text("""
#include <rtthread.h>
#include "board.h"
#include "aic_cmu_reg.h"

int main(void)
{
    rt_uint32_t reg = aic_read32(AIC_CMU_BASE + AIC_CMU_GMAC0_REG);
    rt_kprintf("GMAC clock %x\\n", reg);
    return 0;
}
""")
    config = out / '.config'
    settings = {
        'RT_USING_LWIP': 'y', 'RT_USING_LWIP212': 'y', 'RT_USING_NETDEV': 'y',
        'RT_LWIP_DHCP': 'n', 'RT_LWIP_IPADDR': '"192.168.1.30"',
        'BSP_USING_GMAC0': 'y', 'BSP_GMAC0_MAC_SUFFIX': '0x123456',
    }
    lines = [line for line in config.read_text().splitlines()
             if not any(line.startswith((f'# CONFIG_{k} ', f'CONFIG_{k}=')) for k in settings)]
    config.write_text('\n'.join(lines + [f'CONFIG_{k}={v}' for k, v in settings.items()]) + '\n')
    env = dict(os.environ, RTT_ROOT=str(rtt))
    subprocess.run(['scons', '--pyconfig-silent'], cwd=out, env=env, check=True)
    if 'CONFIG_BSP_USING_GMAC0=y' not in config.read_text():
        raise RuntimeError('GMAC option unavailable')
    subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)


def read_bytes(sock, count, deadline):
    data = bytearray()
    while len(data) < count:
        sock.settimeout(max(0.01, deadline - time.monotonic()))
        chunk = sock.recv(count - len(data))
        if not chunk:
            raise RuntimeError('QEMU closed the network socket')
        data.extend(chunk)
    return data


def exchange(sock, mac):
    # Vary the peer address and check more than two rotations of the RX ring.
    guest = socket.inet_aton('192.168.1.30')
    for i in range(20):
        peer = socket.inet_aton(f'192.168.1.{100 + i}')
        src = bytes([2, 0, 0, 0, 1, i])
        arp = bytes.fromhex('0806000108000604')
        request = b'\xff' * 6 + src + arp + b'\x00\x01' + src + peer + bytes(6) + guest
        expected = src + mac + arp + b'\x00\x02' + mac + guest + src + peer
        sock.sendall(struct.pack('!I', 60) + request.ljust(60, b'\0'))
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            length, = struct.unpack('!I', read_bytes(sock, 4, deadline))
            if not 14 <= length <= 1536:
                raise RuntimeError(f'Unexpected frame length {length}')
            frame = read_bytes(sock, length, deadline)
            if frame.startswith(expected):
                break
        else:
            raise RuntimeError(f'Missing ARP reply {i}')


def exercise(out, binary, machine, mac=None, bad_clock=False):
    cmd = [binary, '-M', machine, '-display', 'none', '-monitor', 'none', '-serial', 'file:console.log',
           '-device', 'loader,file=rtthread.elf,cpu-num=0']
    host, guest = socket.socketpair()
    with host, guest:
        if mac:
            cmd += ['-nic', f'socket,fd={guest.fileno()}']
        log = out / 'console.log'
        log.write_bytes(b'')
        with subprocess.Popen(cmd, cwd=out, pass_fds=(guest.fileno(),)) as proc:
            guest.close()
            try:
                deadline = time.monotonic() + 10
                expected = 0 if bad_clock else (0x3117 if 'd13x' in machine else 0x311d)
                marker = f'GMAC clock {expected:x}\n'.encode()
                while True:
                    console = log.read_bytes().replace(b'\r', b'')
                    if b'msh >' in console and marker in console:
                        break
                    if proc.poll() is not None or time.monotonic() > deadline:
                        raise RuntimeError('missing MSH prompt or incorrect GMAC clock')
                    time.sleep(0.05)
                if bad_clock:
                    if b'cannot supply RMII clocks' not in log.read_bytes():
                        raise RuntimeError('invalid RMII parent accepted')
                    print(machine, 'RMII clock rejection PASS', flush=True)
                    return
                if mac:
                    time.sleep(0.6)
                    exchange(host, bytes.fromhex(mac))
                elif b'RTL8201F not found' not in log.read_bytes():
                    raise RuntimeError('Missing PHY was not reported')
                print(machine, '20 ARP replies PASS' if mac else 'missing PHY PASS', flush=True)
            finally:
                proc.kill()
                print(log.read_text(errors='replace'), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', type=Path, required=True)
    parser.add_argument('--qemu-dir', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        for board, (binary, machine) in BOARDS.items():
            out = Path(tmp) / board
            qemu = args.qemu_dir.resolve() / binary
            # Reject the oscillator bypass and a non-integral 984 MHz parent.
            rejected = Path(tmp) / (board + '-bad-clock')
            d133 = board.startswith('d133')
            build(args.rtt.resolve(), board, rejected, None if d133 else 0x88152800)
            exercise(rejected, qemu, machine, bad_clock=True)
            # 1.2 GHz on D133, 1.5 GHz (24 MHz * 125 / 2) on D213.
            build(args.rtt.resolve(), board, out, 0x88153100 if d133 else 0x88157c01)
            if board.startswith('d133'):
                exercise(out, qemu, machine)
                exercise(out, qemu, 'artinchip-d13x-d133cbv-nor', '02d133123456')
            else:
                exercise(out, qemu, machine, '02d213123456')
