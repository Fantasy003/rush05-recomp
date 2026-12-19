# SPDX-License-Identifier: GPL-3.0-or-later
"""Static-bank and fallback plumbing for the game's own water-edge callback."""
import importlib.util
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("rush_builder", ROOT / "scripts/build_windows.py")
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)


class WaterHooks(unittest.TestCase):
    def test_static_pair_and_yield_order(self):
        program = "#include \"runtime_arm.h\"\n"
        edges = (("023448BC", "bl 0x023461f0", "before"),
                 ("023448C0", "mov r0,r4", "after"))
        for pc, insn, method in edges:
            program += (f"/* {pc}  {pc.lower()} A {insn} */\n"
                        f"    g_cpu.R[15] = 0x{pc}u;\n"
                        "    if (runtime_should_yield()) return;\n")
        with TemporaryDirectory() as directory:
            root = Path(directory)
            bank = root / "sonic_arm9_overlay0_00.c"
            bank.write_text(program)
            for _ in range(2):
                self.assertEqual(builder.patch_recompiled_player_trace_hooks(root),
                                 {pc for pc, _, _ in edges})
                result = bank.read_text()
                for pc, _, method in edges:
                    symbol = "nds_sonic_mania_water_" + method
                    self.assertEqual(result.count(symbol + "(g_cpu.R[4]);"), 1)
                    self.assertIn("if (runtime_should_yield()) return;\n    "
                                  + symbol + "(g_cpu.R[4]);", result)
    def test_fallback_pair_checks_rom_instruction(self):
        patch = (ROOT / "patches/sonic-mania-water.patch").read_text().lower()
        for pc, opcode, method in (("0x023448bc", "0xeb00064b", "before"),
                                   ("0x023448c0", "0xe1a00004", "after")):
            tail = patch.split("case " + pc + "u:", 1)[1].split("break;", 1)[0]
            self.assertIn("if (opcode == " + opcode + "u)", tail)
            self.assertIn("nds_sonic_mania_water_" + method + "(ic.r[4])", tail)


if __name__ == "__main__":
    unittest.main()
