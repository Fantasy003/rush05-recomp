# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a local Windows runner from the user's verified Sonic Rush USA ROM."""

import argparse
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import struct
import subprocess
import sys
from zipfile import ZipFile


PROJECT = Path(__file__).resolve().parents[1]
ROM_SHA1 = "bc617530bb9b6e4179f2e54d7816c38676812dde"
TOML_SHA256 = "6b5172ad4dd6519aec67b919181fa7a38a2234131e5b2afa232dfe444819783e"
RUSH_CONFIG_HASHES = {
    7: "766b20409b7c4dbdac9cee8db90a473503b333521a47ff3ad89e16e6ad51959e",
    9: "75c8a6b964631557942f48fb06d92246150e170b2e9e821583ede0178e1bcaff",
}
ARCHIVES = {
    "nds": "ndsrecomp-f6f136774f43093cd9f60cf3794f82495fb3da2b.zip",
    "nds/external/arm-recomp-core": "arm-recomp-core-705e71b8aff3ad64fe78f77c3c94bd93158554dd.zip",
    "ui": "recomp-ui-01bff9477e6847b2281260f0a9526a85e45b8ba2.zip",
    "sdl": "SDL3-devel-3.4.20-mingw.zip",
}


def unpack_archive(archive, directory):
    directory.mkdir(parents=True, exist_ok=True)
    with ZipFile(archive) as bundle:
        for member in bundle.infolist():
            if member.is_dir():
                continue
            name = PurePosixPath(member.filename)
            parts = name.parts[1:]
            if name.is_absolute() or not parts or any(
                part == ".." or ":" in part or "\\" in part for part in name.parts
            ):
                raise ValueError(f"Unexpected dependency archive path: {name}")
            target = directory.joinpath(*parts)
            if not target.resolve().is_relative_to(directory.resolve()):
                raise ValueError(f"Archive member escapes its destination: {name}")
            target.parent.mkdir(parents=True, exist_ok=True)
            with bundle.open(member) as source, target.open("wb") as destination:
                shutil.copyfileobj(source, destination)


def apply_patches(nds, ui):
    patches = (
        (nds, "ndsrecomp-runner.patch"),
        (nds, "sonic-display.patch"),
        (nds, "sonic-hardware.patch"),
        (nds, "sonic-frame-pacing.patch"),
        (nds, "sonic-wide-scanout.patch"),
        (nds, "sonic-panorama-layers.patch"),
        (nds, "sonic-live-aspect.patch"),
        (nds, "sonic-terrain-alignment.patch"),
        (nds, "sonic-tile-source.patch"),
        (nds, "sonic-stage-upload-bounds.patch"),
        (nds, "sonic-stale-edge-upload.patch"),
        (nds, "sonic-boss-hud.patch"),
        (nds, "sonic-wide-terrain-sync.patch"),
        (nds, "sonic-terrain-diagnostics.patch"),
        (nds, "sonic-presentation-deadlines.patch"),
        (nds, "sonic-pc-settings.patch"),
        (nds, "sonic-wide-sampling.patch"),
        (nds, "sonic-boost-frame-sync.patch"),
        (nds, "sonic-stage-marquee.patch"),
        (nds, "sonic-terrain-upload-matching.patch"),
        (nds, "sonic-boss-transition-matte.patch"),
        (nds, "sonic-chamber-camera.patch"),
        (nds, "sonic-compact-2160p-wide-tiles.patch"),
        (nds, "sonic-emerald-wheel-raster.patch"),
        (nds, "sonic-water-palace-backdrop.patch"),
        (nds, "sonic-menu-wipe-overscan.patch"),
        (nds, "sonic-fast-perspective-factor.patch"),
        (nds, "sonic-compute-fence-error-check.patch"),
        (nds, "sonic-remove-144.patch"),
        (nds, "sonic-hd-2d.patch"),
        (nds, "sonic-altitude-limit-widescreen.patch"),
        (nds, "sonic-special-stage-overscan.patch"),
        (nds, "sonic-dialogue-and-ascent.patch"),
        (nds, "sonic-altitude-cloud-texture.patch"),
        (nds, "sonic-world-map-and-steam.patch"),
        (nds, "sonic-world-map-interface.patch"),
        (nds, "sonic-steam-outlet.patch"),
        (nds, "sonic-player-trace.patch"),
        (nds, "sonic-gamepad-device.patch"),
        (nds, "sonic-underground-backdrops.patch"),
        (nds, "sonic-stage-object-placement.patch"),
        (nds, "sonic-special-portal-anchor.patch"),
        (nds, "sonic-water-surface.patch"),
        (nds, "sonic-special-hud-transparency.patch"),
        (nds, "sonic-special-stage-return.patch"),
        (nds, "sonic-mania-water.patch"),
        (nds, "sonic-mania-lifecycle.patch"),
        (nds, "sonic-mania-wall-grip.patch"),
        (nds, "sonic-mania-dropdash.patch"),
        (nds, "sonic-mania-ordinary-roll.patch"),
        (nds, "sonic-mania-drop-visual.patch"),
        (nds, "sonic-altitude-ready-and-reticle.patch"),
        (nds, "sonic-stage-effects.patch"),
        (nds, "sonic-flight-and-blaze-effects.patch"),
        (nds, "sonic-dead-line-and-flight.patch"),
        (nds, "sonic-widescreen-shared-raster.patch"),
        (nds, "sonic-flight-wall-and-boost-wake.patch"),
        (nds, "sonic-stage-fov.patch"),
        (nds, "sonic-generations-style.patch"),
        (ui, "recomp-ui.patch"),
    )
    for checkout, name in patches:
        # Dependency archives are staged inside the project by default. Apply
        # relative to the archive root, independent of the outer Git checkout.
        env = os.environ | {"GIT_CEILING_DIRECTORIES": str(checkout.parent)}
        subprocess.run(
            ["git", "apply", "--whitespace=nowarn", str(PROJECT / "patches" / name)],
            cwd=checkout, env=env, check=True,
        )
    # ARM state can dispatch only to word-aligned addresses. Filter invalid
    # roots before a function walk splits on them. See NOTICE for the report.
    finder = nds / "recompiler/finder/function_finder.cpp"
    source = finder.read_text(encoding="utf-8")
    anchor = "        if (!current_required && functions_.size() >= max_functions) {"
    if source.count(anchor) != 1:
        raise ValueError("Unsupported function finder source")
    guard = "        if (s.mode == CpuMode::Arm && (s.addr % 4u) != 0u) continue;\n"
    finder.write_text(source.replace(anchor, guard + anchor), encoding="utf-8")
    for source in (PROJECT / "src").iterdir():
        shutil.copyfile(source, nds / "runner/src" / source.name)
    tests_dir = PROJECT / "tests"
    if tests_dir.is_dir():
        for source in tests_dir.iterdir():
            if source.is_file():
                shutil.copyfile(source, nds / "runner/tests" / source.name)
    runner = nds / "runner"
    shutil.copyfile(PROJECT / "cmake/Rush05Runner.cmake", runner / "Rush05Runner.cmake")
    with (runner / "CMakeLists.txt").open("a", encoding="utf-8") as cmake:
        cmake.write('\ninclude("${CMAKE_CURRENT_LIST_DIR}/Rush05Runner.cmake")\n')


def extract_cpu_inputs(rom, nds, images):
    for cpu, header_offset in ((9, 0x20), (7, 0x30)):
        offset, _, _, size = struct.unpack_from("<4I", rom, header_offset)
        if size == 0 or offset + size > len(rom):
            raise ValueError(f"ARM{cpu} ROM section is out of range")
        (images / f"arm{cpu}.bin").write_bytes(rom[offset:offset + size])
    embedded = (nds / "vendor/freebios/freebios_images.cpp").read_text(encoding="utf-8")
    for cpu in (9, 7):
        match = re.search(rf"nds_freebios{cpu}\[\d+\] = \{{(.*?)\}};", embedded, re.S)
        if match is None:
            raise ValueError(f"Could not locate the upstream FreeBIOS ARM{cpu} image")
        values = re.findall(r"0x([0-9a-fA-F]{2})", match.group(1))
        (images / f"freebios{cpu}.bin").write_bytes(bytes(int(value, 16) for value in values))


def extract_arm9_overlay(rom, output, wanted_id):
    # The supported ROM stores both ARM9 overlays uncompressed in its NitroFS FAT.
    fat_offset, fat_size, table_offset, table_size = struct.unpack_from("<4I", rom, 0x48)
    if (fat_offset + fat_size > len(rom) or table_offset + table_size > len(rom)
            or table_size % 32):
        raise ValueError("ARM9 overlay table or FAT is out of range")
    records = struct.iter_unpack("<8I", memoryview(rom)[table_offset:table_offset + table_size])
    for overlay_id, _, size, _, _, _, file_id, flags in records:
        if overlay_id != wanted_id:
            continue
        fat_entry = file_id * 8
        if fat_entry + 8 > fat_size or flags & 0x01000000:
            raise ValueError(f"Expected an uncompressed ARM9 overlay {wanted_id}")
        start, end = struct.unpack_from("<2I", rom, fat_offset + fat_entry)
        if end > len(rom) or end - start != size:
            raise ValueError(f"ARM9 overlay {wanted_id} payload is out of range")
        output.write_bytes(rom[start:end])
        return
    raise ValueError(f"ARM9 overlay {wanted_id} is missing")


def filter_hot_dispatch(dispatch, prior_dispatches):
    # A supplemental bank should fill gaps without taking over existing
    # addresses, even if its function's validated span is longer.
    row = re.compile(r"^ *\{(0x[0-9A-Fa-f]+u, [01]u),", re.M)
    owned = set()
    for path in prior_dispatches:
        owned.update(row.findall(path.read_text(encoding="utf-8")))
    count = 0
    source = dispatch.read_text(encoding="utf-8")
    kept = []
    for line in source.splitlines(keepends=True):
        entry = row.match(line)
        if entry:
            if entry[1] in owned:
                continue
            count += 1
        kept.append(line)
    length = re.compile(r"(const unsigned g_dispatch_\w+_len = )\d+u;")
    updated, matches = length.subn(lambda m: f"{m[1]}{count}u;", "".join(kept))
    if not count or matches != 1:
        raise ValueError(f"Could not filter supplemental dispatch rows in {dispatch.name}")
    dispatch.write_text(updated, encoding="utf-8", newline="\n")


def patch_recompiled_ground_jump_checks(title_banks):
    # The interpreter already filters these exact ROM instructions. Apply
    # the same mask before the generated code updates the guest flags.
    header = (PROJECT / "src/sonic_jump_input.h").read_text(encoding="utf-8")
    addresses = re.findall(r"case 0x([0-9a-fA-F]{8})u:", header)
    if not addresses:
        raise ValueError("Ground jump filter has no ROM instruction addresses")
    matched = 0
    for body in sorted(title_banks.glob("*_[0-9][0-9].c")):
        if "arm9" not in body.stem.split("_"):
            continue
        source = body.read_text(encoding="utf-8")
        updated = source
        for address in addresses:
            pc = address.upper()
            marker = f"/* {pc}  {address.lower()} A ands r0,r0,#0x3 */"
            occurrences = source.count(marker)
            if not occurrences:
                continue
            instruction = f"_r_{pc} = _rn_{pc} & 0x00000003u;"
            masked = f"_r_{pc} = _rn_{pc} & sonic_ground_jump_button_mask();"
            original_count = updated.count(instruction)
            rewritten_count = updated.count(masked)
            if original_count + rewritten_count != occurrences:
                raise ValueError(f"Unexpected ground jump code emitted at {pc} in {body.name}")
            matched += occurrences
            updated = updated.replace(instruction, masked)
        if updated != source:
            if "extern uint32_t sonic_ground_jump_button_mask(void);" not in updated:
                updated = updated.replace(
                    '#include "runtime_arm.h"\n',
                    '#include "runtime_arm.h"\nextern uint32_t sonic_ground_jump_button_mask(void);\n', 1)
            body.write_text(updated, encoding="utf-8", newline="\n")
    return matched



def patch_recompiled_camera_scales(title_banks):
    # Keep the native global scale for 3D and screen-space sprites. Change the
    # operands that control world-space 2D placement and object visibility.
    sites = {
        "02068E68": ("", 4, 4, "", "nds_sonic_object_cull_scale", 0),
        "02068E88": ("", 4, 4, ",#0x2", "nds_sonic_object_cull_scale", 1),
        "0206BAD0": ("", 0, 1, "", "nds_sonic_world_sprite_scale", 0),
        "0206BAD4": ("", 1, 1, ",#0x2", "nds_sonic_world_sprite_scale", 1),
        "0206BB2C": ("", 0, 0, "", "nds_sonic_world_sprite_scale", 0),
        "0206BB40": ("", 2, 0, ",#0x2", "nds_sonic_world_sprite_scale", 1),
        "0206BB64": ("ne", 0, 0, ",#0x2", "nds_sonic_world_sprite_scale", 1),
    }
    patched = 0
    for body in sorted(title_banks.glob("*_[0-9][0-9].c")):
        if "arm9" not in body.stem.split("_"):
            continue
        source = body.read_text(encoding="utf-8")
        updated = source
        for pc, (cond, dest, base, offset, hook, axis) in sites.items():
            marker = f"/* {pc}  {pc.lower()} A ldrsh{cond} r{dest},[r{base}{offset}] */"
            occurrences = source.count(marker)
            if not occurrences:
                continue
            native = f"g_cpu.R[{dest}] = _v_{pc};"
            flags = ", g_cpu.R[6]" if hook == "nds_sonic_world_sprite_scale" else ""
            corrected = (f"g_cpu.R[{dest}] = _base_{pc} == 0x0207CF80u ? "
                         f"(uint32_t)(int32_t)(int16_t){hook}"
                         f"({axis}u, (uint16_t)_v_{pc}{flags}) : _v_{pc};")
            if source.count(native) + source.count(corrected) != occurrences:
                raise ValueError(f"Unexpected camera scale load at {pc} in {body.name}")
            if native in updated:
                declaration = f"extern uint16_t {hook}(unsigned, uint16_t"
                declaration += ", uint32_t);" if flags else ");"
                if declaration not in updated:
                    updated = updated.replace('#include "runtime_arm.h"\n',
                        f'#include "runtime_arm.h"\n{declaration}\n', 1)
                updated = updated.replace(native, corrected)
            patched += occurrences
        if updated != source:
            body.write_text(updated, encoding="utf-8", newline="\n")
    return patched


def patch_recompiled_camera_origin_hooks(title_banks):
    # The stage overlay has both statically recompiled and interpreted entries.
    # Install the same camera phase hooks at the verified ARM sites.
    sites = {
        "0206A5EC": ("ldr r1,[r15,#0x3f4]", "nds_sonic_prepare_segment_sprite", (10, 9), None),
        "020329E8": ("ldr r0,[r10,#0x2c]", "nds_sonic_altitude_wall_sprite_x", (5, 10), 5),
        "0230C314": ("sub r1,r2,#0x2000", "nds_sonic_altitude_enemy_activation_x", (3, 0), 3),
        "02326770": ("ands r0,r0,#0x20000", "nds_sonic_boost_ribbon_flags", (1, 0), 0),
        "02334DCC": ("cmps r0,#0x0", "nds_sonic_piston_scan_flags", (0, 6), 0),
        "02339DD4": ("stm r13!,{r4,r14}", "nds_sonic_begin_native_camera", (), None),
        "02339E5C": ("bl 0x023425d0", "nds_sonic_center_camera", (), None),
        "02339EA4": ("bl 0x0233b684", "nds_sonic_latch_render_origin", (), None),
        "02343DEC": ("bl 0x02345aa8", "nds_sonic_begin_native_camera", (), None),
        "02343DF8": ("ldr r1,[r4,#0x58]", "nds_sonic_restore_render_origin", (), None),
        "0234C5B8": ("bl 0x02031a68", "nds_sonic_homing_hit_animation", (5, 3, 13), 3),
        "0234A6C8": ("blx r1", "nds_sonic_mania_drop_landing", (5, 1), 1),
        "0206A57C": ("ldr r1,[r15,#0x468]", "nds_sonic_drop_visual_angle", (10, 9, 0), 0),
        "0206A5CC": ("add r0,r13,#0x90", "nds_sonic_drop_visual_scale_x", (10, 9, 1), 1),
        "0206A5D0": ("mov r3,#0x1000", "nds_sonic_drop_visual_scale_y", (10, 9, 2), 2),
        "0234B2A0": ("ands r0,r0,#0x80", "nds_sonic_mania_roll_down", (4, 0), 0),
        "0234C168": ("ands r0,r0,#0x80", "nds_sonic_mania_roll_down", (4, 0), 0),
        "0234BDB8": ("cmps r2,#0x80", "nds_sonic_mania_roll_selector", (4, 2), 2),
        "02347158": ("cmps r1,#0x1e0", "nds_sonic_mania_grip_gate", (0, 1), 1),
        "0234ECC0": ("add r13,r13,#0x4", "nds_sonic_attach_glider", (0,), None),
        "02350230": ("ldr r1,[r1,#0x10]", "nds_sonic_portal_anchor", (1, 5), 1),
        "02350330": ("ldr r2,[r0,#0x14]", "nds_sonic_portal_anchor", (0, 5), 0),
        "023503A0": ("ldr r2,[r0,#0x14]", "nds_sonic_portal_anchor", (0, 5), 0),
    }
    count = 0
    for body in sorted(title_banks.glob("*_[0-9][0-9].c")):
        if "arm9" not in body.stem.split("_"):
            continue
        source = body.read_text(encoding="utf-8")
        updated = source
        for pc, (instruction, hook, registers, dest) in sites.items():
            arguments = ", ".join(f"g_cpu.R[{reg}]" for reg in registers)
            types = ", ".join("uint32_t" for _ in registers) or "void"
            assignment = f"g_cpu.R[{dest}] = " if dest is not None else ""
            result = "uint32_t" if dest is not None else "void"
            found = False
            for printed_pc in sorted({pc.lower(), pc}):
                marker = f"/* {pc}  {printed_pc} A {instruction} */"
                occurrences = source.count(marker)
                if not occurrences:
                    continue
                entry = (f"{marker}\n    g_cpu.R[15] = 0x{pc}u;\n"
                         "    if (runtime_should_yield()) return;\n")
                injected = f"{entry}    {assignment}{hook}({arguments});\n"
                if updated.count(entry) != occurrences:
                    raise ValueError(f"Unexpected camera hook site at {pc} in {body.name}")
                updated = updated.replace(injected, entry).replace(entry, injected)
                count += occurrences
                found = True
            declaration = f"extern {result} {hook}({types});"
            if found and declaration not in updated:
                updated = updated.replace('#include "runtime_arm.h"\n',
                    f'#include "runtime_arm.h"\n{declaration}\n', 1)
        # The native glider constructor may temporarily replace one steering
        # call. Keep the original return address and guest dispatch timing.
        glider_marker = "/* 0234ECBC  0234ecbc A bl 0x0234eaec */"
        if glider_marker in source:
            entry = (
                "    g_cpu.R[14] = 0x0234ECC0u;\n"
                "    g_cpu.R[15] = 0x0234EAECu;\n"
            )
            branch = (
                "    if (nds_sonic_restore_glider_args(g_cpu.R)) {\n"
                "        g_cpu.R[14] = 0x0234ECC0u;\n"
                "        g_cpu.R[15] = 0x0230CA50u;\n"
                "        runtime_call_push_return(0x0234ECC0u);\n"
                "        runtime_tick(arm9_refill_cycles(0x0230CA50u));\n"
                "        return;\n"
                "    }\n"
            )
            updated = updated.replace(branch + entry, entry)
            if updated.count(entry) != source.count(glider_marker):
                raise ValueError(f"Unexpected glider branch at 0234ECBC in {body.name}")
            updated = updated.replace(entry, branch + entry)
            declaration = "extern int nds_sonic_restore_glider_args(uint32_t*);"
            if declaration not in updated:
                updated = updated.replace('#include "runtime_arm.h"\n',
                    f'#include "runtime_arm.h"\n{declaration}\n', 1)
            count += source.count(glider_marker)
        if updated != source:
            body.write_text(updated, encoding="utf-8", newline="\n")
    return count


def patch_recompiled_player_trace_hooks(title_banks):
    # The fixed-ARM9 update at 0x0206C3D0 is shared by several tasks. The
    # trace/movement hooks gate on work == [0x0236AC60] at runtime.
    # 0x0204C25C is the private test-only stage-character selector hook (env +
    # arm file gated). 0x0206C528 is the state-callback call site (blx r1,
    # r0 = r5 = work, r1 = [work+0x68]); 0x0206C52C follows the callback (or
    # its skip paths) and precedes the optional 0x020694B0 integration call;
    # 0x0206C540 follows that optional integration call. Install hooks at all
    # four verified ARM sites with the camera-style cooperative yield guards.
    sites = {
        # Paired calls bracket the native overlay-0 water check in builds
        # that statically compile this range; tier3 handles interpreted code.
        "023448BC": ("bl 0x023461f0", "nds_sonic_mania_water_before", (4,)),
        "023448C0": ("mov r0,r4", "nds_sonic_mania_water_after", (4,)),
        "0204C25C": ("ldr r0,[r15,#0x2c4]", "nds_sonic_test_stage_character_hook", ()),
        "0206C528": ("blx r1", "nds_sonic_player_callback_before", (5, 1)),
        "0206C52C": ("ldr r0,[r5,#0x58]", "nds_sonic_player_callback_after", (5,)),
        "0206C540": ("ldr r0,[r15,#0x1b8]", "nds_sonic_player_integrate_after", (5,)),
    }
    installed = set()
    for body in sorted(title_banks.glob("*_[0-9][0-9].c")):
        if "arm9" not in body.stem.split("_"):
            continue
        source = body.read_text(encoding="utf-8")
        updated = source
        for pc, (instruction, hook, registers) in sites.items():
            arguments = ", ".join(f"g_cpu.R[{reg}]" for reg in registers)
            types = ", ".join("uint32_t" for _ in registers)
            found = False
            for printed_pc in sorted({pc.lower(), pc}):
                marker = f"/* {pc}  {printed_pc} A {instruction} */"
                occurrences = source.count(marker)
                if not occurrences:
                    continue
                entry = (f"{marker}\n    g_cpu.R[15] = 0x{pc}u;\n"
                         "    if (runtime_should_yield()) return;\n")
                injected = f"{entry}    {hook}({arguments});\n"
                if updated.count(entry) != occurrences:
                    raise ValueError(f"Unexpected player trace hook site at {pc} in {body.name}")
                updated = updated.replace(injected, entry).replace(entry, injected)
                installed.add(pc)
                found = True
            declaration = f"extern void {hook}({types});"
            if found and declaration not in updated:
                updated = updated.replace('#include "runtime_arm.h"\n',
                    f'#include "runtime_arm.h"\n{declaration}\n', 1)
        if updated != source:
            body.write_text(updated, encoding="utf-8", newline="\n")
    return installed


def patch_recompiled_gimmick_culling(title_banks):
    sites = {
        "02032924": ("add r1,r13,#0x50", 1, "_r_", "nds_sonic_piston_tile_position_matrix",
                     "{value}, g_cpu.R[6], g_cpu.R[10]", "uint32_t, unsigned, uint32_t"),
        "0206C420": ("ldrsh r0,[r5,#0x50]", 0, "_v_", "nds_sonic_piston_cull_extent",
                     "0u, {value}, g_cpu.R[5]", "unsigned, uint32_t, uint32_t"),
        "0206C428": ("ldrsh r0,[r5,#0x52]", 0, "_v_", "nds_sonic_piston_cull_extent",
                     "1u, {value}, g_cpu.R[5]", "unsigned, uint32_t, uint32_t"),
        "0231A880": ("add r0,r6,r0", 0, "_r_", "nds_sonic_steam_sprite_position",
                     "{value}, 0u, g_cpu.R[7], g_cpu.R[4]", "uint32_t, unsigned, uint32_t, uint32_t"),
        "0231A894": ("add r3,r5,r1", 3, "_r_", "nds_sonic_steam_sprite_position",
                     "{value}, 1u, g_cpu.R[7], g_cpu.R[4]", "uint32_t, unsigned, uint32_t, uint32_t"),
        "02323004": ("add r2,r12,#0x120", 2, "_r_", "nds_sonic_segment_cull_limit",
                     "0u, {value}", "unsigned, uint32_t"),
        "0232302C": ("add r1,r3,#0xe0", 1, "_r_", "nds_sonic_segment_cull_limit",
                     "1u, {value}", "unsigned, uint32_t"),
        "02334D9C": ("sub r2,r10,r2", 2, "_r_", "nds_sonic_mirage_drop_bound",
                     "{value}, g_cpu.R[6], 0u", "uint32_t, uint32_t, unsigned"),
        "02334DAC": ("add r2,r2,r3", 2, "_r_", "nds_sonic_mirage_drop_bound",
                     "{value}, g_cpu.R[6], 1u", "uint32_t, uint32_t, unsigned"),
    }
    patched = 0
    for body in sorted(title_banks.glob("*_[0-9][0-9].c")):
        if "arm9" not in body.stem.split("_"):
            continue
        source = body.read_text(encoding="utf-8")
        updated = source
        for pc, (instruction, dest, prefix, hook, args, types) in sites.items():
            occurrences = sum(source.count(f"/* {pc}  {printed_pc} A {instruction} */")
                              for printed_pc in {pc.lower(), pc})
            if not occurrences:
                continue
            operand = f"{prefix}{pc}"
            native = f"g_cpu.R[{dest}] = {operand};"
            widened = f"g_cpu.R[{dest}] = {hook}({args.format(value=operand)});"
            if source.count(native) + source.count(widened) != occurrences:
                raise ValueError(f"Unexpected segment visibility test at {pc} in {body.name}")
            updated = updated.replace(native, widened)
            declaration = f"extern uint32_t {hook}({types});"
            if declaration not in updated:
                updated = updated.replace('#include "runtime_arm.h"\n',
                    f'#include "runtime_arm.h"\n{declaration}\n', 1)
            patched += occurrences
        if updated != source:
            body.write_text(updated, encoding="utf-8", newline="\n")
    return patched


def build(options):
    if os.name != "nt":
        raise ValueError("This build script targets Windows x64")
    if options.jobs < 1:
        raise ValueError("--jobs must be positive")
    rom = options.rom.read_bytes()
    if len(rom) != 67108864 or hashlib.sha1(rom).hexdigest() != ROM_SHA1:
        raise ValueError("Provide your original, unmodified Sonic Rush USA Nintendo DS ROM (ASCE, rev 0)")

    configs = {}
    for cpu, expected in RUSH_CONFIG_HASHES.items():
        path = (options.rush_config_dir / f"arm{cpu}.toml").resolve()
        if hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest() != expected:
            raise ValueError(f"Use the pinned upstream rushrecomp ARM{cpu} config listed in README.md")
        configs[cpu] = path
    if hashlib.sha256(options.toml_header.read_bytes()).hexdigest() != TOML_SHA256:
        raise ValueError("Use the unmodified toml++ 3.4.0 single header")
    for archive in ARCHIVES.values():
        if not (options.archives / archive).is_file():
            raise ValueError(f"Missing dependency archive: {archive}")
    compiler_path = options.toolchain.resolve() / "bin"
    cmake = compiler_path / "cmake.exe"
    if not cmake.is_file():
        raise ValueError("--toolchain must point to an extracted w64devkit x64 directory")
    if not shutil.which("git"):
        raise ValueError("Git for Windows must be available in PATH")
    env = os.environ.copy()
    env["PATH"] = str(compiler_path) + os.pathsep + env["PATH"]
    workspace = options.work_dir.resolve()
    workspace.mkdir(parents=True, exist_ok=False)
    for relative, filename in ARCHIVES.items():
        print(f"Staging {filename}", flush=True)
        unpack_archive(options.archives / filename, workspace / relative)
    nds = workspace / "nds"
    ui = workspace / "ui"
    sdl = workspace / "sdl/x86_64-w64-mingw32"
    apply_patches(nds, ui)
    if options.experimental_arm7_coverage:
        entries = (PROJECT / "config/arm7-runtime-entries.toml").read_text(encoding="utf-8")
        arm7 = workspace / "arm7-runtime.toml"
        upstream = configs[7].read_text(encoding="utf-8")
        arm7.write_text(upstream.rstrip() + "\n\n" + entries, encoding="utf-8")
        configs[7] = arm7
    images = workspace / "images"
    images.mkdir()
    extract_cpu_inputs(rom, nds, images)
    if options.experimental_arm9_coverage:
        extract_arm9_overlay(rom, images / "arm9-overlay0.bin", 0)
        extract_arm9_overlay(rom, images / "arm9-overlay1.bin", 1)
        # This bank covers the fixed subrange observed in the Water Palace trace.
        overlay0 = (images / "arm9-overlay0.bin").read_bytes()
        (images / "arm9-water-palace.bin").write_bytes(overlay0[0x3A380:0x9A380])
    del rom

    cmake_options = [
        "-G", "MinGW Makefiles", "-DCMAKE_BUILD_TYPE=Release",
        "-DNDSRECOMP_COMPILER_CACHE=OFF", "-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
        f"-DNDSRECOMP_TOMLPP_HEADER={options.toml_header.resolve()}",
    ]

    def run(*command, extra_env=None):
        subprocess.run(command, check=True, env=env | (extra_env or {}), cwd=workspace)

    def compile_target(directory, target):
        run(str(cmake), "--build", str(directory), "--target", target, "-j", str(options.jobs))

    recompiler_build = workspace / "recompiler-build"
    run(str(cmake), "-S", str(nds / "recompiler"), "-B", str(recompiler_build), *cmake_options)
    compile_target(recompiler_build, "nds_recompile")
    recompile = recompiler_build / "nds_recompile.exe"
    title_banks = workspace / "title-banks"
    title_banks.mkdir()
    freebios_banks = nds / "generated"
    freebios_banks.mkdir(exist_ok=True)
    for cpu in (9, 7):
        shards = 32 if cpu == 9 else 16
        title_bank = f"sonic_arm{cpu}_main"
        run(str(recompile), "--config", str(configs[cpu]), "--bin", str(images / f"arm{cpu}.bin"),
            "--out", str(title_banks), "--bank", title_bank, "--shards", str(shards))
        expected = [title_banks / f"{title_bank}_{index:02}.c" for index in range(shards)]
        expected.append(title_banks / f"{title_bank}_dispatch.c")
        if any(not path.is_file() for path in expected):
            raise ValueError(f"Recompiler failed to produce all of the ARM{cpu} title bank files")
        run(str(recompile), "--config", str(nds / f"bios/freebios{cpu}.toml"),
            "--bin", str(images / f"freebios{cpu}.bin"), "--out", str(freebios_banks),
            "--bank", f"freebios_arm{cpu}")
        # FreeBIOS direct boot needs no retail BIOS bank. The runtime linker
        # still expects these symbols, so supply an empty registry entry.
        (freebios_banks / f"arm{cpu}_bios.c").write_text(
            "/* This direct-boot build has no retail BIOS bank. */\n", encoding="utf-8")
        (freebios_banks / f"arm{cpu}_bios_dispatch.c").write_text(
            '#include "runtime_arm.h"\n'
            f'const NdsDispatchEntry g_dispatch_arm{cpu}_bios[1] = {{ {{0}} }};\n'
            f'const unsigned g_dispatch_arm{cpu}_bios_len = 0;\n', encoding="utf-8")

    checked_banks = []
    if options.experimental_arm7_coverage:
        checked_banks.append(("arm7-wram-hot", "arm7.bin", 4))
        checked_banks.append(("arm7-replay-wram", "arm7.bin", 4))
        checked_banks.append(("arm7-boss-wram", "arm7.bin", 4))
    if options.experimental_arm9_coverage:
        checked_banks.extend((
            ("arm9-main-coverage", "arm9.bin", 4),
            ("arm9-overlay-coverage", "arm9-overlay0.bin", 8),
            ("arm9-overlay-hot", "arm9-overlay0.bin", 4),
            ("arm9-water-palace", "arm9-water-palace.bin", 8),
            ("arm9-replay-main", "arm9.bin", 4),
            ("arm9-replay-overlay0", "arm9-overlay0.bin", 4),
            ("arm9-replay-overlay1", "arm9-overlay1.bin", 8),
            ("arm9-boss-hit", "arm9-overlay0.bin", 4),
        ))
    registration = ["sonic_arm9_main", "sonic_arm7_main"]
    registration += [f"sonic_{config.replace('-', '_')}" for config, _, _ in checked_banks]
    (title_banks / "registration-order.txt").write_text(
        "\n".join(registration) + "\n", encoding="utf-8")
    for config, image, shards in checked_banks:
        bank = f"sonic_{config.replace('-', '_')}"
        run(str(recompile), "--config", str(PROJECT / "config" / f"{config}.toml"),
            "--bin", str(images / image), "--out", str(title_banks), "--bank", bank,
            "--shards", str(shards), "--validate-live-bytes",
            extra_env={"NDSRECOMP_NO_RELOC_SCAN": "1"})
        dispatch = title_banks / f"{bank}_dispatch.c"
        if not dispatch.is_file():
            raise ValueError(f"Recompiler failed to produce {bank}")
        if config.endswith("-hot"):
            cpu_prefix = bank.split("_", 2)[1]
            filter_hot_dispatch(dispatch, (path for path in
                title_banks.glob(f"sonic_{cpu_prefix}_*_dispatch.c") if path != dispatch))

    patched_jump_checks = patch_recompiled_ground_jump_checks(title_banks)
    if options.experimental_arm9_coverage and not patched_jump_checks:
        raise ValueError("ARM9 overlay banks contain no patched ground jump checks")
    print(f"Ground jump checks using PC Settings: {patched_jump_checks}", flush=True)
    patched_scales = patch_recompiled_camera_scales(title_banks)
    print(f"Camera scale loads using the PC viewport: {patched_scales}", flush=True)
    patched_origin_hooks = patch_recompiled_camera_origin_hooks(title_banks)
    print(f"Camera origin hooks: {patched_origin_hooks}", flush=True)
    patched_gimmick_culling = patch_recompiled_gimmick_culling(title_banks)
    print(f"Camera gimmick visibility hooks: {patched_gimmick_culling}", flush=True)
    patched_player_trace = patch_recompiled_player_trace_hooks(title_banks)
    required = {"0204C25C", "0206C528", "0206C52C", "0206C540"}
    if missing := required - patched_player_trace:
        raise ValueError(f"Missing main player hook sites: {sorted(missing)}")
    # Overlay coverage varies by build. Uncompiled water sites use tier3.
    print(f"Player trace hooks: {sorted(patched_player_trace)}", flush=True)

    runner_build = workspace / "runner-build"
    run(str(cmake), "-S", str(nds / "runner"), "-B", str(runner_build), *cmake_options,
        "-DNDS_BOOTSTRAP_FIRMWARE=ON", "-DNDS_ENABLE_COMPUTE_RENDERER=ON",
        "-DNDS_SDL_BACKEND=SDL3", f"-DSDL3_DIR={sdl / 'lib/cmake/SDL3'}",
        f"-DNDS_RECOMP_UI_ROOT={ui}", f"-DNDS_TITLE_BANK_DIR={title_banks}",
        f"-DNDS_TITLE_ROM_SHA1={ROM_SHA1}", "-DNDS_TITLE_VERSION=rush05-recomp")
    compile_target(runner_build, "nds_runner")
    output = workspace / "SonicRush"
    output.mkdir()
    shutil.copyfile(runner_build / "SonicRush.exe", output / "SonicRush.exe")
    shutil.copyfile(sdl / "bin/SDL3.dll", output / "SDL3.dll")
    shutil.copyfile(PROJECT / "config/game.toml", output / "game.toml")
    run(str(output / "SonicRush.exe"), "--check-rom", str(options.rom.resolve()))
    print(f"Local build ready: {output / 'SonicRush.exe'}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom", type=Path, required=True)
    parser.add_argument("--archives", type=Path, required=True)
    parser.add_argument("--rush-config-dir", type=Path, required=True)
    parser.add_argument("--toml-header", type=Path, required=True)
    parser.add_argument("--toolchain", type=Path, required=True)
    parser.add_argument("--work-dir", type=Path, default=PROJECT / "build")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--experimental-arm7-coverage", action="store_true",
                        help="Compile additional ROM-matched ARM7 code after boot relocation")
    parser.add_argument("--experimental-arm9-coverage", action="store_true",
                        help="Compile additional ARM9 startup and gameplay code with runtime byte checks")
    args = parser.parse_args()
    try:
        build(args)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Build failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
