# SPDX-License-Identifier: GPL-3.0-or-later
"""Both runner backends consult Drop Dash at the verified, native landing call only."""
from pathlib import Path
import importlib.util
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("rush_builder", ROOT / "scripts/build_windows.py")
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)


class DropDashHooks(unittest.TestCase):
    def test_generated_bank_is_checked_and_idempotent(self):
        marker = "/* 0234A6C8  0234a6c8 A blx r1 */"
        contents = ('#include "runtime_arm.h"\n' + marker + '\n'
                    '    g_cpu.R[15] = 0x0234A6C8u;\n    if (runtime_should_yield()) return;\n')
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            bank = root / "sonic_arm9_overlay0_00.c"
            bank.write_text(contents, encoding="utf-8")
            for _ in range(2):
                self.assertEqual(builder.patch_recompiled_camera_origin_hooks(root), 1)
                text = bank.read_text(encoding="utf-8")
                self.assertEqual(text.count("g_cpu.R[1] = nds_sonic_mania_drop_landing(g_cpu.R[5], g_cpu.R[1]);"), 1)
                self.assertIn("extern uint32_t nds_sonic_mania_drop_landing(uint32_t, uint32_t);", text)
            bank.write_text(contents.replace("A blx r1", "A blx r2"))
            self.assertEqual(builder.patch_recompiled_camera_origin_hooks(root), 0)

    def test_interpreter_retains_original_target_on_fallback(self):
        patch = (ROOT / "patches/sonic-mania-dropdash.patch").read_text(encoding="utf-8")
        self.assertIn("case 0x0234a6c8u:", patch)
        self.assertIn("if (opcode == 0xe12fff31u)", patch)
        self.assertIn("ic.R[1] = nds_sonic_mania_drop_landing(ic.R[5], ic.R[1]);", patch)
        self.assertNotIn("ic.R[15] =", patch)


if __name__ == "__main__":
    unittest.main()
