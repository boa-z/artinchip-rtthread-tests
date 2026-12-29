#!/usr/bin/env python3
"""Build isolated E907 diagnostics with a separate BSP and New Common tree."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
D133 = 'd133cbs-qfn88-v1-2'
D126 = 'd126fxr-demo-v1-1'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel', type=Path, required=True)
    parser.add_argument('--bsp', type=Path, required=True, help='RT-Thread tree with the native board')
    parser.add_argument('--board', choices=(D133, D126), default=D133)
    parser.add_argument('--profile', choices=('baseline', 'direct', 'shv', 'chain', 'missing'), required=True)
    parser.add_argument('--out', type=Path)
    parser.add_argument('--count-traps', action='store_true', help='instrument trap counts separately from timing')
    args = parser.parse_args()
    vector = args.kernel / 'libcpu/risc-v/common/vector_gcc.S'
    if args.profile == 'baseline' and 'call    riscv_irq_stack_top' not in vector.read_text():
        parser.error('The baseline needs the original stack lookup and the nesting fix')
    source = args.bsp.resolve() / 'bsp/artinchip' / args.board
    out = (args.out or ROOT / 'build' / args.board / args.profile).resolve()
    if out.exists() and any(out.iterdir()):
        parser.error('Select an empty output directory')
    out.mkdir(parents=True, exist_ok=True)
    ignore = shutil.ignore_patterns('build', 'dist', '__pycache__', '.sconsign*', '*.elf', '*.map', '*.bin')
    shutil.copytree(source, out, ignore=ignore, dirs_exist_ok=True)
    shutil.copytree(source.parent / 'libraries', out / 'libraries', ignore=ignore)
    with (out / 'rtconfig.py').open('a') as config:
        config.write("\nVENDOR = 't-head'\n")
        if args.count_traps:
            config.write("LFLAGS += ' -Wl,--wrap=rt_hw_trap'\n")

    # Exercise the vendor handoff without changing the standalone BSP branches.
    port = out / 'libraries/soc' / ('e907.c' if args.board == D133 else 'd12p/port/interrupt.c')
    text = port.read_text()
    first = text.index('#define CSR_MEXSTATUS')
    hooks = text.index('rt_ubase_t platform_get_clint_base')
    text = text[:first] + '#include <e907.h>\n\n' + text[hooks:]
    text = text.replace('    rt_uint32_t count;\n\n', '').replace('    int irq;\n\n', '')
    first = text.index('    /* tinySPL')
    last = text.index('    riscv_timer_init();') if args.board == D133 else text.rindex('}')
    text = text[:first] + '''    thead_e907_prepare_clic(AIC_CLIC_BASE);
    csr_set(CSR_TVEC, 3);
    rt_hw_interrupt_init();
''' + text[last:]
    if args.profile in ('shv', 'missing'):
        text = text.replace('return RISCV_CLIC_QUIRK_MINTTHRESH;',
                            'return RISCV_CLIC_QUIRK_MINTTHRESH | RISCV_CLIC_QUIRK_SHV;')
    port.write_text(text)
    options = {
        'shv': '#define RISCV_CLIC_USE_COMMON_VECTORS\n',
        'chain': '#define RISCV_CLIC_MNXTI_BUDGET 8\n',
    }
    header = out / 'board/board.h'
    guard = '#define __BOARD_H__\n'
    header.write_text(header.read_text().replace(guard, guard + options.get(args.profile, '')))
    test = (ROOT / 'boards' / D133 / 'main.c').read_text()
    defines = f'#define PROFILE "{args.profile}"\n#define EXPECT_SHV {int(args.profile == "shv")}\n'
    if args.count_traps:
        defines += '#define COUNT_TRAPS\n'
    (out / 'applications/main.c').write_text(defines + test)
    subprocess.run(['scons', '-j8'], cwd=out, check=True,
                   env=dict(os.environ, RTT_ROOT=str(args.kernel.resolve())))
    print(out / 'rtthread.bin')


if __name__ == '__main__':
    main()
