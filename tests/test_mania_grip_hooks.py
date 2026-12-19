# SPDX-License-Identifier: GPL-3.0-or-later
"""Require both backend hooks to filter only the verified native CMP operand."""
import importlib.util
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("rush_builder", ROOT / "scripts/build_windows.py")
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)


class GripHooks(unittest.TestCase):
    def test_filter_before_native_cmp(self):
        stmt = "g_cpu.R[1] = nds_sonic_mania_grip_gate(g_cpu.R[0], g_cpu.R[1]);"
        source = ('#include "runtime_arm.h"\n'
                  '/* 02347158  02347158 A cmps r1,#0x1e0 */\n'
                  '    g_cpu.R[15] = 0x02347158u;\n'
                  '    if (runtime_should_yield()) return;\n')
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            bank = root / "sonic_arm9_overlay0_00.c"
            bank.write_text(source)
            for _ in range(2):
                self.assertEqual(builder.patch_recompiled_camera_origin_hooks(root), 1)
                result = bank.read_text()
                self.assertEqual(result.count(stmt), 1)
                self.assertIn('if (runtime_should_yield()) return;\n    ' + stmt, result)
                self.assertIn('extern uint32_t nds_sonic_mania_grip_gate(uint32_t, uint32_t);', result)

    def test_default_roll_banks(self):
        sites = [("0234B2A0", "ands r0,r0,#0x80", "down", 0),
                 ("0234C168", "ands r0,r0,#0x80", "down", 0),
                 ("0234BDB8", "cmps r2,#0x80", "selector", 2)]
        for pc, insn, method, dest in sites:
            with self.subTest(pc=pc), TemporaryDirectory() as d:
                root = Path(d)
                bank = root / "sonic_arm9_overlay0_00.c"
                bank.write_text(f'#include "runtime_arm.h"\n/* {pc}  {pc.lower()} A {insn} */\n'
                                f'    g_cpu.R[15] = 0x{pc}u;\n    if (runtime_should_yield()) return;\n')
                for _ in range(2):
                    self.assertEqual(builder.patch_recompiled_camera_origin_hooks(root), 1)
                    text = bank.read_text()
                    symbol = "nds_sonic_mania_roll_" + method
                    self.assertEqual(text.count(f"g_cpu.R[{dest}] = {symbol}(g_cpu.R[4], g_cpu.R[{dest}]);"), 1)
                    self.assertIn(f'extern uint32_t {symbol}(uint32_t, uint32_t);', text)
                patch = (ROOT / "patches/sonic-mania-ordinary-roll.patch").read_text().lower()
                self.assertIn("case 0x" + pc.lower() + "u:", patch)
                self.assertIn("if (opcode == " + ("0xe3520080u" if dest==2 else "0xe2100080u") + ")", patch)

    def test_interpreter_guards_opcode_and_preserves_other_registers(self):
        patch = (ROOT / "patches/sonic-mania-wall-grip.patch").read_text().lower()
        self.assertIn('pages[(0x02347158u >> 12) & 1023u] = true;', patch)
        case = patch.split('case 0x02347158u:', 1)[1].split('break;', 1)[0]
        self.assertIn('if (opcode == 0xe3510e1eu)', case)
        self.assertIn('ic.r[1] = nds_sonic_mania_grip_gate(ic.r[0], ic.r[1]);', case)


if __name__ == "__main__":
    unittest.main()
