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


def exercise(out, qemu, machine, expected, *, generic=False, polling=False):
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
                               [contact(2, 'end')], position(0, 32767 if generic else 24576), [contact(0, 'end')]):
                    qmp(proc, 'input-send-event', events=events)
                if generic or polling:
                    console(host, b'TOUCH events PASS')
                    return
                for attempt in range(3):
                    console(host, f'TOUCH IRQ {attempt} ready'.encode())
                    for events in ([contact(2, 'begin'), *position(2, 8192)],
                                   position(2, 16384), [contact(2, 'end')]):
                        qmp(proc, 'input-send-event', events=events)
                console(host, b'TOUCH events PASS')
            finally:
                proc.kill()


def configure(out, env, keys, disabled=()):
    config = out / '.config'
    requested = set(keys) | set(disabled)
    lines = [line for line in config.read_text().splitlines()
             if not any(line.startswith((f'# CONFIG_{key} ', f'CONFIG_{key}=')) for key in requested)]
    config.write_text('\n'.join(lines + [f'CONFIG_{key}=y' for key in keys]) + '\n')
    subprocess.run(['scons', '--pyconfig-silent'], cwd=out, env=env, check=True)


def run_board(rtt, board, qemu, machine, out):
    copy_board(rtt, board, out)
    tests = Path(__file__).resolve().parents[1] / 'tests'
    main = out / 'applications/main.c'
    shutil.copyfile(tests / 'touch_native.c', main)
    shutil.copyfile(tests / 'gt911_fixture.h', main.with_name('gt911_fixture.h'))
    kconfig = out / 'Kconfig'
    kconfig.write_text(kconfig.read_text().replace('../../..', str(rtt)).replace('../libraries', 'libraries'))
    port = 2 if board.startswith('d133') else 3
    keys = ['RT_USING_DM', 'BSP_USING_I2C0', f'BSP_USING_I2C{port}', 'BSP_USING_GT911']
    config = out / '.config'
    env = dict(os.environ, RTT_ROOT=str(rtt))
    configure(out, env, keys)
    selected = set(config.read_text().splitlines())
    missing = [key for key in keys + ['RT_USING_TOUCH'] if f'CONFIG_{key}=y' not in selected]
    if 'CONFIG_RT_TOUCH_PIN_IRQ=y' in selected:
        raise RuntimeError('BSP GT911 must not force pin IRQ handling on unrelated touch devices')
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
    reset = 10 if port == 2 else 8
    irq = f'irq-gpios = <&gpio 0 {reset + 1} 0>;'
    if original.count(irq) != 1:
        raise RuntimeError('Expected one GT911 interrupt pin')
    invalid_pin = b'skipped gpio provider=1 PASS'
    invalid_gpio = b'skipped gpio provider=0 PASS'
    for name, tree, expected in [
        ('default', original, b'ready 5d 100000 100000 i2c0=1'),
        ('alternate', alternate, b'ready 14 333333 328767 i2c0=0'),
        ('wrong alias', wrong_alias, b'ready 5d 100000 100000 i2c0=0'),
        ('invalid rate', invalid_rate, b'ready 5d 100000 100000 i2c0=0'),
        ('disabled panel', disabled, b'skipped disabled PASS'),
        ('missing reg', missing_reg, b'skipped missing PASS'),
        ('oversized reg', oversized, b'skipped oversized PASS'),
        ('missing reset', original.replace(f'reset-gpios = <&gpio 0 {reset} 1>;', ''), invalid_pin),
        ('duplicate irq', original.replace(irq, irq[:-1] + ', <&gpio 1 7 0>;'), invalid_pin),
        ('unknown phandle', original.replace(irq, 'irq-gpios = <0x123456 0 0 0>;'), invalid_pin),
        ('missing irq', original.replace(irq, ''), invalid_pin),
        ('same pins', original.replace(irq, f'irq-gpios = <&gpio 0 {reset} 0>;'), invalid_pin),
        ('invalid offset', original.replace(irq, 'irq-gpios = <&gpio 0 32 0>;'), invalid_pin),
        ('invalid bank', original.replace(irq, 'irq-gpios = <&gpio 7 0 0>;'), invalid_pin),
        ('truncated irq', original.replace(irq, f'irq-gpios = <&gpio 0 {reset + 1}>;'), invalid_pin),
        ('wrong provider', original.replace(irq, 'irq-gpios = <&i2c0 0 0 0>;'), invalid_pin),
        ('disabled gpio', original + '\n&gpio { status = "disabled"; };\n', invalid_gpio),
        ('short gpio', original + '\n&gpio { reg = <0x18700000 0x100>; };\n', invalid_gpio),
        ('bad gpio cells', original.replace('#gpio-cells = <3>', '#gpio-cells = <17>'), invalid_gpio),
        ('wrong bank irq', original.replace(' 68', ' 69'), invalid_gpio),
    ]:
        dts.write_text(tree)
        subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
        exercise(out, qemu, machine, expected)
        print(board, 'I2C GT911', name, 'PASS', flush=True)

    # Only the extra QEMU profiles wrap I2C. Keep the stock tests unmodified.
    rtconfig = out / 'rtconfig.py'
    options = rtconfig.read_text()
    wrapped = options + "\nLFLAGS += ' -Wl,--wrap=rt_i2c_transfer'\n"
    rtconfig.write_text(wrapped)
    dts.write_text(original)
    for mode in (0, 2, 3, 4):
        main.write_text(f'#define GT911_MODE {mode}\n' + (tests / 'touch_native.c').read_text())
        subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
        exercise(out, qemu, machine, b'ready 5d 100000 100000 i2c0=1', polling=mode == 4)
        print(board, 'GT911', 'polling fallback' if mode == 4 else f'mode {mode}', 'PASS', flush=True)

    rtconfig.write_text(options)
    shutil.copyfile(tests / 'touch_native.c', main)
    dts.write_text(original)
    config.write_text(config.read_text().replace('CONFIG_RT_USING_DM=y', '# CONFIG_RT_USING_DM is not set'))
    subprocess.run(['scons', '--pyconfig-silent'], cwd=out, env=env, check=True)
    if 'CONFIG_RT_USING_DM=y' in config.read_text().splitlines():
        raise RuntimeError('Static test still uses DM')
    subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
    exercise(out, qemu, machine, b'ready static')
    print(board, 'GT911 static PASS', flush=True)

    # Other touch devices may enable the framework pin IRQ option. The BSP
    # must still handle its own line with the legacy device API.
    configure(out, env, keys + ['RT_TOUCH_PIN_IRQ'], disabled=['RT_USING_DEVICE_OPS'])
    selected = set(config.read_text().splitlines())
    if 'CONFIG_RT_TOUCH_PIN_IRQ=y' not in selected or 'CONFIG_RT_USING_DEVICE_OPS=y' in selected:
        raise RuntimeError('Expected legacy device API with touch pin IRQ enabled')
    subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
    exercise(out, qemu, machine, b'ready 5d 100000 100000 i2c0=1')
    print(board, 'GT911 legacy API with pin IRQ PASS', flush=True)

    # Enable the generic Goodix driver on the same bus. Request both drivers
    # so that Kconfig has to enforce single ownership of the panel.
    keys += ['RT_USING_DEVICE_OPS', 'RT_USING_INPUT', 'RT_INPUT_TOUCHSCREEN', 'RT_INPUT_TOUCHSCREEN_GOODIX',
             'RT_USING_REGULATOR']
    # Exercise the touch bridge with and without generic pin IRQ support.
    if port == 3:
        keys.append('RT_TOUCH_PIN_IRQ')
    configure(out, env, keys, disabled=['RT_TOUCH_PIN_IRQ'] if port == 2 else [])
    selected = set(config.read_text().splitlines())
    for key in set(keys) | {'RT_TOUCH_PIN_IRQ'}:
        if (f'CONFIG_{key}=y' in selected) != (key in keys and key != 'BSP_USING_GT911'):
            raise RuntimeError(f'Unexpected generic input configuration: {key}')
    for mode in (1, 0, 2, 3, 4):
        tree = original
        if mode == 3:
            tree += f'\n&i2c{port} {{ touchscreen@5d {{ touchscreen-inverted-x; touchscreen-swapped-x-y; }}; }};\n'
        elif mode == 4:
            tree += f'\n&i2c{port} {{ touchscreen@5d {{ touchscreen-size-x = <1024>; touchscreen-size-y = <600>; }}; }};\n'
        dts.write_text(tree)
        rtconfig.write_text(options if mode == 1 else wrapped)
        main.write_text(f'#define GT911_MODE {mode}\n' + (tests / 'goodix_native.c').read_text())
        subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
        exercise(out, qemu, machine, f'ready input {mode}'.encode(), generic=True)
        print(board, 'Goodix input', 'polling fallback' if mode == 4 else f'mode {mode}', 'PASS', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', type=Path, required=True)
    parser.add_argument('--qemu-dir', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        for board, (binary, machine) in BOARDS.items():
            run_board(args.rtt.resolve(), board, args.qemu_dir.resolve() / binary, machine, Path(tmp) / board)
