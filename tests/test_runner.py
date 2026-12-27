# SPDX-License-Identifier: Apache-2.0
import io
import unittest

from tools.run import CASES, FINISHED, SD, classify, exchange, run


class SerialStub:
    def __init__(self, reply):
        self.reply = reply
        self.pending = b''
        self.commands = []

    @property
    def in_waiting(self):
        return min(7, len(self.pending))

    def write(self, data):
        cmd = data.decode().strip()
        self.commands.append(cmd)
        if cmd == 'utest_list':
            self.pending = (''.join(f'[testcase name]:{case};\n' for case in CASES) + 'msh />').encode()
        else:
            self.pending = self.reply.format(case=cmd.split()[-1]).encode()

    def read(self, count):
        data, self.pending = self.pending[:count], self.pending[count:]
        return data


END = '[==========] [ utest    ] finished\n'
PASS = '[  PASSED  ] [ result   ] testcase ({case})\n' + END


class RunnerTests(unittest.TestCase):
    def test_no_card(self):
        port = SerialStub(PASS)
        results = run(port, io.BytesIO(), CASES, False, 1)
        self.assertEqual(set(results), set(CASES))
        self.assertEqual({case for case in results if results[case] == 'SKIP'}, SD)
        self.assertEqual(list(results.values()).count('PASS'), len(CASES) - len(SD))
        self.assertEqual(len(port.commands), 1 + len(CASES) - len(SD))

    def test_required_card(self):
        port = SerialStub(PASS.replace('PASSED', 'FAILED'))
        results = run(port, io.BytesIO(), sorted(SD), True, 1)
        self.assertEqual(set(results.values()), {'FAIL'})

    def test_not_passed(self):
        self.assertEqual(classify('a', 'SKIP\n' + PASS.format(case='a')), 'SKIP')
        self.assertEqual(classify('a', PASS.format(case='b')), 'ERROR')
        self.assertEqual(classify('a', END), 'ERROR')
        self.assertEqual(classify('a', '[ FAILED ] [ result ] testcase cleanup (a)\n' + PASS.format(case='a')), 'FAIL')

    def test_aborted(self):
        for response, expected in [('tinySPL (full)', 'RESET'), ('', 'TIMEOUT')]:
            state, _ = exchange(SerialStub(response), io.BytesIO(), 'test', FINISHED, 0.1)
            self.assertEqual(state, expected)
