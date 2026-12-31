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

from test_gpio import BOARDS, copy_board


def build(rtt, board, out):
    copy_board(rtt, board, out)
    kconfig = out / 'Kconfig'
    kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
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


def exercise(out, binary, machine, mac=None):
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
                while b'msh >' not in log.read_bytes():
                    if proc.poll() is not None or time.monotonic() > deadline:
                        raise RuntimeError('Board did not reach MSH')
                    time.sleep(0.05)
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
            build(args.rtt.resolve(), board, out)
            if board.startswith('d133'):
                exercise(out, qemu, machine)
                exercise(out, qemu, 'artinchip-d13x-d133cbv-nor', '02d133123456')
            else:
                exercise(out, qemu, machine, '02d213123456')
