# ArtInChip RT-Thread Tests

Board diagnostics and serial regression tests for native ArtInChip RT-Thread BSPs. The first target is **D213ECV-DEMO-V4-0** with the D213ECV C906, GT911 panel and W25N01GV SPI NAND.

The firmware registers 13 RT-Thread utest cases and retains the R10d FinSH commands for interactive use. The host runner saves a serial transcript and a JSON report per run. It runs individual cases by name. Flashing, reboot and destructive media operations are manual steps.

## Native D13x and D21x GPIO regression

Build [the shared GPIO BSP](https://github.com/boa-z/rt-thread/commit/d19d710ed17f3ac30eee80b814cf9a42300b05e8)
with SCons, kconfiglib, dtc and the bare-metal RISC-V toolchain.
Use [ArtInChip QEMU](https://github.com/boa-z/qemu-artinchip/commit/5e32fea553fc3238d47662a4ba4038d98aaa17d3)
with both riscv32-softmmu and riscv64-softmmu.

~~~sh
python3 tools/test_gpio.py --rtt ../rt-thread-aic-native --qemu-dir ../qemu/build
~~~

The runner copies each BSP and replaces the application in a temporary directory.
It boots both the default configuration and a device model build. The latter
resolves two GPIO specifiers on bank B and checks their offsets, polarity,
pulls and provider binding. Both configurations check output latches, open-drain
release, input pulls, pin numbering, masking, re-enabling and callback
replacement on PB.6 and PB.7. Each board must print `GPIO PASS`. The Demo88
model has 8 MiB of PSRAM, so the runner limits the test copy to 8 MiB.
The D133CCS firmware uses 16 MiB. Run this diagnostic only in QEMU.

## Native UART, RTC and watchdog regression

Use the [D133 and D213 peripheral BSP](https://github.com/boa-z/rt-thread/commit/d19d710ed17f3ac30eee80b814cf9a42300b05e8)
and the same QEMU binaries as the GPIO test. Install SCons and kconfiglib.
Run on a POSIX host with socket pairs and file descriptor passing.

~~~sh
python3 tools/test_peripherals.py --rtt ../rt-thread-aic-native --qemu-dir ../qemu/build
~~~

The runner enables UART1 through UART7 and RTC alarms in temporary BSP copies.
Install the device tree compiler (dtc) for the DM builds. Each architecture runs
Serial v1, v2 with interrupts and v2 with BSP_UART_DMA. A fourth run enables
RT_USING_DM with UART DMA, checks the CLIC or PLIC mapping and reset hook,
then repeats the peripheral checks. Seven socket pairs verify
separate transmit paths and interrupt-driven replies. The v2 run sends
193 bytes, receives 49 bytes and reopens each port with the opposite
blocking modes before another round trip. In the DMA profile the guest
checks the request ports and descriptor counts, then repeats UART1 with
five outstanding memory copies, after releasing the channels, with the
DMA interrupt masked and after restoring it. The host waits for a one-byte
marker before replying. The guest masks the UART interrupt until the
49-byte burst has accumulated in the emulated FIFO. Internal UART1 loopback
also exercises simultaneous nonblocking RX and TX on two DMA channels.
One pass closes the port with both completions pending. A second pass
reopens it and compares the entire loopback payload.
D133 also checks PD2–PD5 and PE0–PE9 function selection. D213 UART2 is tested at the
controller level only. The RTC test sets a fixed time and expects one alarm.
The watchdog test checks invalid timeouts, time left, feeding, stopping and
restarting. It deliberately lets the final timeout expire. The runner requires
the UART and RTC success messages, the final watchdog marker and a QMP
watchdog reset event. QEMU instruction counting keeps guest timing independent
of host scheduling. Run only in the emulator.

## Native buses, sensors, storage and graphics

Use [the dual-board BSP](https://github.com/boa-z/rt-thread/commit/d19d710ed17f3ac30eee80b814cf9a42300b05e8)
and the ArtInChip QEMU revision above. Run from this repository with SCons,
the RISC-V toolchain and RT-Thread Kconfig dependencies available.

~~~sh
python3 tools/test_io.py --rtt ../rt-thread-aic-native --qemu-dir ../qemu/build
~~~

The runner builds temporary configurations and attaches an erased W25N01GV
and a patterned 64 MiB SD image. Each application verifies GT911 ID after
an I²C NACK, both raw THS channels, PWM configuration and bounds, SPI
transmit using READ ID, NAND page reads, unaligned multi-sector SD reads
with guard bytes, and RGB565 fill, copy and stride overflow rejection.
Both boards run GPAI and SPI DMA with ADC v1 and ADC v2. An additional
DM run checks SPI aliases, NAND and SD access without DFS, including SPI1
registration on D213. This disposable build delays the audio stop thread
by 12 ms after DMA completion and still requires exactly 5120 frames at
each sample rate. The v2 tests
check invalid masks, a short buffer, 16 successive GPAI conversions and
the order of the two thermal samples. Another D133 run checks I²C1 and
UART3–7 registration with GPAI off and SPI in FIFO mode. Expect seven
`IO PASS` markers on the stock model and three with `--can`, which
runs only the v1 variants. These are simulator tests only.

The same tests check I²C speed ceilings, repeated START, rejected messages
and recovery. PWM1 drives a 100 ms high-resolution event across the 16-bit
counter limit. PWM2 runs one-shot and periodic callbacks alongside the
backlight. ADC v2 test copies initialize PLL_INT1 to 1.2 GHz and PLL_FRA0
just above 1.2 GHz. The tests check QSPI and SDMC divisors of 25 and 13,
preservation of the fractional setting and rejected divider requests.
Other I/O copies retain the 24 MHz oscillator bypass. The LVDS tests
check GE and DE divide a 984 MHz parent by five before comparing frames.

The I/O build checks that the linked ELF overrides both weak RISC-V
D-cache range hooks. The guest exercises aligned and unaligned ranges.
QEMU does not verify physical cache coherence, which needs hardware testing.

Five simultaneous memory-copy tickets exercise DMA pool exhaustion,
out-of-order collection, guard bytes, stale tickets and recovery after a
masked completion IRQ. The tests inspect DMA configuration registers
because QEMU accepts both RAM port numbers on either architecture.
The finite-chain test submits eight noncontiguous copies with repeated
sources and mixed lengths, then checks the interrupt mask, completed
descriptor count, payloads and guard bytes. It also rejects overlapping
segments and tests channel reuse after cancellation.

### Device tree I²C and GT911 touch

Run `python3 tools/test_touch.py --rtt ../rt-thread-aic-native --qemu-dir ../qemu/build`.
Each board runs 31 cases, including 20 BSP device trees, one static build and
a legacy device API build with framework pin IRQs enabled. QMP supplies
two contacts for the polling test. The guest checks coordinates, preserves
the first finger when the report order changes and verifies both releases.

The interrupt test checks a busy pin and verifies that a polling close leaves
another handler enabled. It then opens the device three times. Each press,
move and release must wake a waiting thread from the pin ISR before any I²C
read. For both level triggers, the last open verifies that a report arriving
while masked is delivered on re-enable. The test also checks automatic masking,
rejection of a level open without an RX callback and IRQ release on close.

Four additional BSP cases and five generic Goodix cases exercise rising,
falling, low and high triggers and a failed configuration read. The QEMU
boards default to falling edges. Only the extra modes use a test linker
wrapper to change the emulated panel configuration or fail its read.
Run these tests only in QEMU.

The generic profile requests both drivers and checks Kconfig selects Goodix
alone. It checks the full contact set on `input0`, one `touch0` callback per
frame, independent releases, the final pixel, X inversion with swapped axes,
and polling with device tree dimensions when the configuration read fails.
Removing the I²C client must release both devices and the IRQ while leaving
the bus available.

The default panel uses address 0x5d at 100 kHz. A second configuration selects
0x14 through the reset pins and requests 333333 Hz, giving 328767 Hz. A short
register range, an inconsistent alias and a 199 Hz limit must each prevent
I²C0 from registering while the panel bus still works. Negative tests cover
disabled or malformed devices, invalid GPIO references, duplicate pins and
incorrect bank interrupts. Some deliberately invalid trees produce dtc warnings.

### Optional CAN loopback

The stock emulator at `5e32fea553` models CAN_INTR as write-one-to-clear.
D13x User Manual 12.6.5.4 and D21x User Manual 11.6 describe read-to-clear
TX/error flags and RX held until FIFO release. The stock model can leave the
interrupt asserted indefinitely. Use the following test fixture in a
disposable emulator checkout for the additional four standard/extended
data and remote frames on CAN0. It changes the model for all users of that
CAN device, including the D21x qtest that expects the old semantics.
Keep this build separate from the stock regression build.

~~~sh
git -C ../qemu-can apply "$PWD/tools/qemu-can-rc.patch"
ninja -C ../qemu-can/build qemu-system-riscv32 qemu-system-riscv64
python3 tools/test_io.py --rtt ../rt-thread-aic-native --qemu-dir ../qemu-can/build --can
~~~

## RMII and lwIP

Run `python3 tools/test_gmac.py --rtt ../rt-thread-aic-native --qemu-dir ../qemu/build`
on a POSIX host. Each simulated NIC connects only to a local socket pair.
The test checks that GMAC rejects the 24 MHz bypass and a 984 MHz parent.
With a 1.2 GHz parent on D133 and 1.5 GHz on D213 it expects twenty distinct ARP replies with the configured MAC,
crossing two full RX ring rotations. The same D133 ELF runs on Demo88
NAND without a PHY (boot must continue) and on D133CBV NOR with RTL8201F.
D213 uses its standard machine. This does not verify real PHY wiring.

## High-speed USB host and mass storage

Run `python3 tools/test_usbh.py --rtt ../rt-thread-aic-native --qemu-dir ../qemu/build`.
This attaches a disposable FAT16 disk to D133 USB0 and D213 USB1.
Both must mount the volume and read the 1024-byte AIC.BIN pattern.
Set `AIC_USB_TRACE=1` for QEMU mass-storage traces. The initial SCSI
TEST UNIT READY can return CHECK CONDITION. CherryUSB reports a generic
CSW error and retries after REQUEST SENSE. A successful mount and byte
comparison are required even if enumeration succeeds.

The D133 test copy links newlib-nano (requires nano.specs). With GCC 16
full newlib, memcmp uses an unaligned word load on a FAT header. The E907
model at 5e32fea553 does not implement MXSTATUS.MM. Recheck the normal
library on physical hardware. Never connect a host-mode USB0 port to a PC.

## Audio DMA and LVDS scanout

The I/O test also plays five blocks at each of 8, 12, 16, 24, 32 and 48 kHz.
It checks the exact increase of the codec TX counter, the amplifier output
latch before, during and after playback, and a concurrent NAND read.
These checks do not measure an analog waveform or sound quality.

Build QEMU with Pixman and run
`python3 tools/test_lvds.py --rtt ../rt-thread-aic-native --qemu-dir ../qemu/build`.
The runner captures both QMP scanouts. Every pixel of the first red frame
and the second green/blue split frame must match after the VSYNC fence.
It also checks an invalid rectangle, a misaligned flip and D133 backlight control.
The physical panel, wiring, polarity and illumination still need board tests.

The native workflow pins both source revisions. It runs on pushes touching
the test suites or workflow and on manual dispatch, with separate stock
and CAN fixture binaries. All jobs are read-only and use disposable media.

## Standalone distribution checks

Run `python3 tools/test_dist.py --rtt ../rt-thread-aic-native` in the same
toolchain environment. It exports both boards with `scons --dist`, removes
the external RTT_ROOT from the build environment and compiles the exported
projects. The default, minimal, legacy device API with ADC v2, timer and memory DMA without SPI or audio, UART DMA with the legacy device API, combined
peripheral (with and without RT_USING_DM) and conflicting pin profiles each start from the original
configuration. A requested feature silently disabled by Kconfig fails the
test unless the profile explicitly expects that exclusion. These sixteen builds
check configuration and linking only.

## Board-tested release images

The board operator reported normal operation of both RT-Thread images from
[firmware-build-4-1](https://github.com/boa-z/artinchip-firmware/releases/tag/firmware-build-4-1).
The hashes below identify the published assets. The operator supplied the
filenames and reported the results without a serial transcript or local digests.

| Image | Release SHA-256 |
| --- | --- |
| d133cbs-qfn88-v1-2.img | `2ea87a716213e0489145e9c2f583b3cc115f74dffd83b342843b0abf3c168fa2` |
| d213ecv-demo-v4-0.img | `f7f1a1611999b8b40fc6a5cef57a004cc4e6472a3eae4920daa88de0ce1252cb` |

The shared GPIO driver is a later development change and requires fresh board tests.

## Build the diagnostic application

Use Linux, Python 3.9 or newer, SCons, a GNU RISC-V bare-metal toolchain and a local LVGL v9.6.1 source tree with RT-Thread support. The reference build used riscv64-unknown-elf GCC 10.2.0. The BSP provides startup, peripheral drivers and the LVGL port. Use the tested [RT-Thread revision](https://github.com/boa-z/rt-thread/commit/f1b5230805420d510d17eaeeab48bb84ccb7d9d1).

~~~sh
git clone https://github.com/boa-z/rt-thread.git --branch bsp/artinchip-d21x ../rt-thread
git -C ../rt-thread checkout --detach f1b5230805420d510d17eaeeab48bb84ccb7d9d1
git clone --depth 1 --branch v9.6.1 https://github.com/lvgl/lvgl.git ../lvgl
export RTT_EXEC_PATH=/path/to/riscv64-unknown-elf/bin
python3 tools/build.py --rtt ../rt-thread --lvgl ../lvgl -j 8
~~~

The build copies sources to a fresh directory, uses the checked-in diagnostic configuration and generates rtconfig.h with SCons. Use --out to choose a new directory for each build. The default profile produces **build/readonly/rtthread.bin** and disables NAND programming and erase. Use this binary as seg0.bin with the D213 bootloader and image packaging procedure in the [BSP README](https://github.com/boa-z/rt-thread/blob/f1b5230805420d510d17eaeeab48bb84ccb7d9d1/bsp/artinchip/d213ecv-demo-v4-0/README.md#building-an-aiburn-image). Bootloader files, LVGL sources and the vendor SDK are supplied separately.

## Run over UART0

Fit J15 with power off, leave PB.6 and PB.7 open, connect the display and GT911, and boot the test firmware. Wait for LVGL initialization and the FinSH prompt. Close other serial terminals before running the host tool. Use a dedicated board with the watchdog idle. The tests temporarily change CAN mode and backlight duty, install GPIO handlers, exercise the watchdog and schedule an RTC alarm.

~~~sh
python3 -m pip install pyserial==3.5
python3 tools/run.py --port /dev/ttyUSB0 --image build/readonly/rtthread.bin
python3 tools/run.py --port /dev/ttyUSB0 --with-sd
python3 tools/run.py --port /dev/ttyUSB0 --case bsp.d213.wdt
~~~

The first command to the target is utest_list. The script then runs the registered cases one at a time. It records PASS, FAIL, SKIP, ERROR, TIMEOUT or RESET in runs/<UTC timestamp>/report.json and saves the raw stream in uart.log. The optional image digest identifies the file supplied by the operator. A timeout or reset stops the run. A missing case, an unexpected skip, any failed case or a run with zero passes returns a nonzero exit code.

| Area | Case suffix after bsp.d213. | Preconditions |
| --- | --- | --- |
| GPIO and CAN | gpio, can.loopback, can.filter | PB.6/7 open, J15 installed |
| CPU and timing | fpu.context, wdt, rtc | Hardware RTC, unused watchdog |
| Display and inputs | ge, pwm, i2c3, keyadc | LVDS panel, PWM3_B, GT911 at 0x5d, GPAI6 |
| NAND | spinand.ro | FIT at 0x180000, W25N01GV |
| TF | sdcard, sdcard.limits | Insert card before boot and pass --with-sd |

A successful run reports 11 passes and two skips without --with-sd or 13 passes with the card. With --with-sd a missing sd0 fails the tests. The legacy r10check command covers 12 cases and requires a card. Run canfilter separately. Manual utest examples follow.

~~~text
utest_list
utest_run -thread bsp.d213.fpu.context
utest_run -thread bsp.d213.spinand.ro
~~~

Run the host parser tests with Python's standard library.

~~~sh
python3 -m unittest discover -s tests
~~~

## Manual tests

- Run canfilter with J15 installed. Expect 4/4 with rc=0, restore=0 and close=0 on each controller for standard and extended data and remote frames. The test also rejects an invalid bank, list mode and a duplicate attachment. It checks that stop/start retains the bank and that closing and reopening restores reception without an explicit start command.
- Disconnect SPI1 peripherals. Run spicheck to check transfer lengths and guard bytes. For data comparison, bridge PB.9 (MISO) to PB.10 (MOSI) with power off and run spicheck loop. Both commands intentionally request an invalid 16-bit configuration first, so expect one spi10 configuration error followed by 32/32 for modes 0–3. Use the NAND cycle below for TX DMA payload verification on SPI0.
- Connect CANH to CANH and CANL to CANL between CAN0 and CAN1 for cantest bus stress. Expect 800 frames.
- Run edgecheck and briefly ground PB.6 before releasing it. Use tone 48000 100 and tone 16000 100 to check the speaker.
- Mount a writable FAT volume with mount sd0 / elm. The sdfile test creates /rttd213.tmp exclusively, writes and verifies 1 MiB and removes the file. Run umount / before removing the card.
- With the root mount point free, attach a high-speed USB drive with an MBR FAT32 partition. Inspect lsusb -v, list device and ls /. Use usbcheck only while /dev/sda is unmounted.

### Destructive NAND tests

**The write-enabled profile can erase existing data.** Reserve physical blocks 924 through 955 inclusive in your board's NAND layout before using this profile. This is a 4 MiB region beginning at 0x07380000. Check the actual image layout and any previous use of the medium. Enabling this profile does not create a flash partition.

~~~sh
python3 tools/build.py --rtt ../rt-thread --lvgl ../lvgl --nand-write -j 8
~~~

Package build/nand/rtthread.bin and boot it. The following example erases block 924, programs all 64 pages, verifies data and user OOB bytes, and compares the two adjacent blocks. Run verify again after a physical power cycle before cleaning the test data.

~~~text
nandrw cycle 924
reboot
nandrw verify 924
~~~

After the power-cycle check, nandrw clean 924 verifies the pattern before erasing. The explicit nandrw erase 924 operation also accepts nonblank blocks. The serial regression suite never calls these commands.

## Test history and provenance

The [D133CCS board results](results/d133ccs-4b80dc0f91.csv) cover the D133CBS-QFN88-V1-2 with 16 MiB SiP PSRAM and SPI NAND. The manual FinSH diagnostic image used [BSP 4b80dc0f91](https://github.com/boa-z/rt-thread/commit/4b80dc0f911a8bacbe5f361de0fad42bab8bb5ac) and reported a build time of Dec 28 2026 03:24:44. The archived diagnostic image has SHA-256 4a729e067a1ba5d98efc09fa7bdc7416688b9352ca92f942ccbb52fbfa685c72. The memory check sampled one 32-bit word per 64 bytes across a 15 MiB allocation. Two equal-priority workers checked ft0 and fcsr across preemption.

[Historical R10d results](results/r10d.csv) map board observations to the earlier D213 test suite. They describe the R10d image built from the pre-squash BSP and external diagnostics. The new utest firmware has separate build and run records. Keep generated firmware, UART logs and local environment data outside version control.

The board checks were adapted from the D213 R10d diagnostics. The test naming and serial protocol follow the [earlier ArtInChip utest tools](https://github.com/boa-z/rt-thread/tree/858c06bb34/bsp/artinchip/tools). The firmware uses the RT-Thread device APIs. This repository is licensed under Apache-2.0.

## E907 CLIC diagnostics

Use the D133CCS NAND BSP at `989eb450b7` or the D126FCR NOR BSP at `7f6ac4d05e` with the New Common CLIC patches based on `33f2e03a52`. Set `RTT_EXEC_PATH` to the bare-metal GNU RISC-V toolchain directory. The builder copies the selected board into an empty output directory and adapts its interrupt handoff there. The board and kernel paths can point to different worktrees.

~~~sh
python3 tools/build_clic.py --kernel /path/to/rt-thread-clic --bsp /path/to/rt-thread --profile direct
python3 tools/build_clic.py --kernel /path/to/rt-thread-clic --bsp /path/to/rt-thread --profile shv
python3 tools/build_clic.py --kernel /path/to/rt-thread-clic --bsp /path/to/rt-thread --profile chain
python3 tools/build_clic.py --kernel /path/to/rt-thread-clic --bsp /path/to/rt-thread --profile chain --count-traps --out build/count-chain
~~~

The default target is D133CBS-QFN88-V1-2. For D126FCR add `--board d126fxr-demo-v1-1`. Each output contains `rtthread.bin` for the board-specific tinySPL FIT. The `direct` profile uses the optimized software entry. The `shv` profile uses a common address table with hardware edge acknowledgement. The `chain` profile permits up to eight dispatches per trap. Use `missing` to check fallback when the BSP requests SHV without a table. For `baseline` use a kernel tree containing only the CLIC nesting fix and the T-Head handoff header, with the original IRQ stack lookups.

Reserve CLIC sources 80 and 81 for these diagnostics. Keep UART4/5 on D133 or UART2/3 on D126 idle. The firmware owns their software handlers until reboot. Run `clicbench` and `fpall` from the UART0 shell. Expect two low-level deliveries, one higher-level preemption, depth 2, resumed=1, awake=1, MIL=0, advancing ticks, 5098 low IRQs, guard=55aa1234 and zero register errors in both 128-round tests. The preemption window checks t4–t6, a6–a7, all FP registers and fcsr. The voluntary yield checks fs0–fs11 and fcsr.

Record the first run after reset and at least five warm runs per profile with identical clocks, cache settings and console traffic. Each run samples 1000 software-pended edges. The first window includes the pending store and C dispatch. The return window includes the ISR epilogue and the caller's observation loop. The reported maximum is the slowest observation in the sample. The 4096-event burst re-pends the same source from its ISR. Compare throughput using the 4 MHz timer. Use `--count-traps` separately to verify the dispatch bound because the wrapper changes the timing. QEMU instruction counts are only a proxy for software work. Use silicon for cycle and latency comparisons.
