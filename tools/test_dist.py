#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check portable SCons distributions, optional driver builds and pin exclusions."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from test_gpio import BOARDS


def profiles(d133):
    names = ['GPAI', 'PWM', 'AUDIO', 'CAN0', 'I2C0', 'GT911', 'TSEN', 'SPI0', 'W25N01GV',
             'SDMC1', 'CLOCK_TIMER', 'DMA_MEMCPY', 'GMAC0', 'GE', 'I2C2' if d133 else 'I2C3', 'LVDS0' if d133 else 'LVDS1',
             'USBH0' if d133 else 'USBH1']
    full = {'BSP_USING_' + name for name in names}
    full.update({'RT_USING_LWIP', 'RT_USING_NETDEV', 'RT_USING_CHERRYUSB', 'RT_CHERRYUSB_HOST',
                 'RT_CHERRYUSB_HOST_EHCI_CUSTOM', 'RT_CHERRYUSB_HOST_MSC', 'BSP_SPI_RX_DMA',
                 'BSP_SPI_TX_DMA', 'BSP_LCD_DOUBLE_BUFFER'})
    yield 'default', set(), set(), set()
    yield 'minimal', set(), {
        'RT_USING_CONSOLE', 'RT_USING_FINSH', 'RT_USING_DEVICE_OPS', 'BSP_USING_WDT',
        'BSP_USING_RTC', 'BSP_USING_GPIO', 'BSP_USING_UART0', 'BSP_USING_I2C0',
        'BSP_USING_I2C3', 'BSP_USING_GPAI',
    }, set()
    yield 'legacy device API and ADC v2', {
        'BSP_USING_UART1', 'BSP_USING_GPAI', 'BSP_USING_TSEN', 'RT_USING_ADC_V2',
        'BSP_USING_W25N01GV', 'BSP_USING_SPI0', 'BSP_USING_PWM', 'BSP_USING_CAN0',
        'BSP_USING_SDMC1', 'BSP_USING_GE', 'BSP_USING_CLOCK_TIMER',
    }, {'RT_USING_DEVICE_OPS'}, {'RT_USING_ADC_V1'}
    yield 'timer and memory DMA only', {'BSP_USING_CLOCK_TIMER', 'BSP_USING_DMA_MEMCPY'}, {
        'BSP_USING_PWM', 'BSP_USING_AUDIO', 'BSP_USING_SPI0', 'BSP_SPI_RX_DMA', 'BSP_SPI_TX_DMA',
    }, set()
    yield 'UART DMA only', {'RT_USING_SERIAL_V2', 'BSP_USING_UART1', 'BSP_UART_DMA'}, {
        'RT_USING_SERIAL_V1', 'RT_USING_DEVICE_OPS', 'BSP_USING_DMA_MEMCPY', 'BSP_USING_AUDIO',
        'BSP_SPI_RX_DMA', 'BSP_SPI_TX_DMA',
    }, set()
    yield 'device tree and PIC', full | {'RT_USING_DM'}, set(), set()
    yield 'combined', full, set(), set()
    # Request both owners and check which one Kconfig actually selects.
    conflicts = {'RT_USING_LWIP', 'BSP_USING_GMAC0', 'BSP_USING_UART5', 'BSP_USING_GPAI'}
    if d133:
        yield 'conflicts', conflicts | {'BSP_USING_I2C1'}, set(), {'BSP_USING_GMAC0', 'BSP_USING_GPAI'}
    else:
        yield 'conflicts', conflicts | {'BSP_USING_SPI1'}, set(), {'BSP_USING_SPI1'}


def check_relink(out, env):
    """A linker script change alone must update the ELF in a standalone build."""
    script = out / 'link.lds'
    original = script.read_text()
    marker = '__dist_relink_test'
    prefix = os.getenv('RTT_CC_PREFIX') or 'riscv64-unknown-elf-'
    nm = os.path.join(os.getenv('RTT_EXEC_PATH', ''), prefix + 'nm')

    def rebuild():
        subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
        return subprocess.check_output([nm, out / 'rtthread.elf'], text=True)

    try:
        script.write_text(original + f'\n{marker} = 1;\n')
        if marker not in rebuild():
            raise RuntimeError('link.lds change did not reach the ELF')
    finally:
        script.write_text(original)
    if marker in rebuild():
        raise RuntimeError('ELF retained a stale linker symbol')


def exercise(rtt, board):
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / board
        env = os.environ.copy()
        env.pop('RTT_ROOT', None)
        subprocess.run(['scons', '--dist', '--project-path=' + str(out)], env=env,
                       cwd=rtt / 'bsp/artinchip' / board, check=True)
        config = out / '.config'
        original = config.read_text().splitlines()
        for name, enable, disable, excluded in profiles(board.startswith('d133')):
            lines = [line for line in original if not any(
                line.startswith((f'CONFIG_{key}=', f'# CONFIG_{key} ')) for key in enable | disable)]
            lines.extend(f'CONFIG_{key}=y' for key in sorted(enable))
            lines.extend(f'# CONFIG_{key} is not set' for key in sorted(disable))
            config.write_text('\n'.join(lines) + '\n')
            subprocess.run(['scons', '--pyconfig-silent'], cwd=out, env=env, check=True)
            active = {line[7:-2] for line in config.read_text().splitlines()
                      if line.startswith('CONFIG_') and line.endswith('=y')}
            wrong = (enable - excluded - active) | ((disable | excluded) & active)
            if wrong:
                raise RuntimeError(f'{board} {name}: unexpected Kconfig selection {sorted(wrong)}')
            subprocess.run(['scons', '-j4'], cwd=out, env=env, check=True)
            if name == 'device tree and PIC':
                check_relink(out, env)
            print(board, name, 'dist PASS', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rtt', type=Path, required=True)
    args = parser.parse_args()
    for target in BOARDS:
        exercise(args.rtt.resolve(), target)
