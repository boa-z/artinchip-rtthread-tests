#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run individual RT-Thread utests via FinSH and retain the serial transcript."""

import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import sys
import time

# Based on boa-z/rt-thread bsp/artinchip/tools/utest_common.py at 858c06bb34.
PROMPT = re.compile(r'msh\s+(?:[^>\s]+\s*)?>')
LISTED = re.compile(r'\[testcase name\]:([^;\r\n]+);')
RESULT = re.compile(r'\[\s*(PASSED|FAILED)\s*\]\s*\[\s*result\s*\]\s*testcase(?: init| cleanup)? \(([^)]+)\)')
FINISHED = re.compile(r'\[=+\]\s*\[\s*utest\s*\]\s*finished')
ANSI = re.compile(r'\x1b\[[0-9;]*m')
SD = {'bsp.d213.sdcard', 'bsp.d213.sdcard.limits'}
CASES = ['bsp.d213.' + suffix for suffix in (
    'gpio', 'can.loopback', 'can.filter', 'fpu.context', 'ge', 'wdt', 'rtc', 'keyadc',
    'i2c3', 'pwm', 'spinand.ro', 'sdcard', 'sdcard.limits')]


def classify(name, text):
    results = [state for state, case in RESULT.findall(text) if case == name]
    if 'FAILED' in results or 'Not find' in text:
        return 'FAIL'
    if results != ['PASSED'] or not FINISHED.search(text):
        return 'ERROR'
    if re.search(r'\bSKIP\b', text):
        return 'SKIP'
    return 'PASS'


def exchange(port, log, command, end, timeout):
    port.write((command + '\r').encode('ascii'))
    deadline = time.monotonic() + timeout
    data = bytearray()
    while time.monotonic() < deadline:
        chunk = port.read(port.in_waiting or 1)
        if not chunk:
            continue
        log.write(chunk)
        log.flush()
        data.extend(chunk)
        text = ANSI.sub('', data.decode('utf-8', 'replace'))
        if 'tinySPL (' in text or 'Thread Operating System' in text:
            return 'RESET', text
        if end.search(text):
            return 'DONE', text
    return 'TIMEOUT', data.decode('utf-8', 'replace')


def run(port, log, cases, sd_present, timeout):
    status, text = exchange(port, log, 'utest_list', PROMPT, timeout)
    if status != 'DONE':
        return {'utest_list': status}
    listed = set(LISTED.findall(text))
    results = {}
    for name in cases:
        if name not in listed:
            results[name] = 'ERROR'
        elif name in SD and not sd_present:
            results[name] = 'SKIP'
        else:
            status, text = exchange(port, log, 'utest_run -thread ' + name, FINISHED, timeout)
            results[name] = classify(name, text) if status == 'DONE' else status
        print(f'{name} {results[name]}', flush=True)
        if results[name] in ('TIMEOUT', 'RESET'):
            break
    return results


def main():
    import serial
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', required=True)
    parser.add_argument('--baud', type=int, default=115200)
    parser.add_argument('--timeout', type=int, default=45, help='seconds per command')
    parser.add_argument('--with-sd', action='store_true', help='require a TF card present at boot')
    parser.add_argument('--case', action='append', choices=CASES, dest='cases')
    parser.add_argument('--image', type=Path, help='record a local firmware file digest for traceability')
    args = parser.parse_args()
    started = datetime.now(timezone.utc)
    out = Path('runs') / started.strftime('%Y%m%dT%H%M%S.%fZ')
    out.mkdir(parents=True)
    report = {'started': started.isoformat(), 'with_sd': args.with_sd}
    if args.image:
        import hashlib
        report['image_sha256'] = hashlib.sha256(args.image.read_bytes()).hexdigest()
    try:
        with serial.Serial(args.port, args.baud, timeout=0.1, write_timeout=2) as port, (out / 'uart.log').open('wb') as log:
            port.reset_input_buffer()
            results = run(port, log, args.cases or CASES, args.with_sd, args.timeout)
    except serial.SerialException as exc:
        print(exc, file=sys.stderr)
        results = {'serial': 'ERROR'}
    report['results'] = results
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(out)
    if not any(value == 'PASS' for value in results.values()):
        return 1
    return int(any(value != 'PASS' and not (value == 'SKIP' and name in SD and not args.with_sd)
                   for name, value in results.items()))


if __name__ == '__main__':
    sys.exit(main())
