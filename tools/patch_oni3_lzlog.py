#!/usr/bin/env python3
"""Onimusha 3: diagnostic logging for the title_j.ldt black screen (idempotent).

Symptom: sound plays, the screen stays black, and the log has

    58D2E0 #7  pkt=009DE850 N=1   hdr=334D494F ...        (valid "OIM3" packet)
    58D2E0 #8  pkt=009DE850 N=207 hdr=212EE12D F9590567 ... (not a packet: looks like compressed data)
    pool allocation failed (#1): N=207 ...; packet skipped

so the title image is never built and every later frame has 0 draws. The packets come out of the CPK
unpacker (sub_006D1850 start, sub_006D18A0 step, sub_006D1630 LZ core), so this patch logs, in game_*.c:

  [oni3-cpk]  6D1850 entry   header magic, size field, source pointer
  [oni3-step] 6D18A0 entry   requested bytes, bytes left in the stream, mode, continue flag
  [oni3-step] 6D18A0 exit    which return was taken (A=no bytes left, B=bad mode, C=first call, D=continuation),
                             eax and bytes left afterwards
  [oni3-lz]   6D1630 exit    bytes produced, destination, source bytes still unread (ebx, should be 0),
                             ring position, source position and the first 16 bytes written
  [oni3-bad]  58D2E0 entry   64 bytes of any packet whose first dword is not 'OIM3' (0x334D494F)

Reading it: the first [oni3-bad] line gives pkt=XXXXXXXX. Find the last [oni3-lz] line whose dst..dst+len
covers that address: if len is short, or src_left is not 0, the decoder stopped early; if no line covers it,
something else wrote over the buffer after the decode.

Usage: python tools/patch_oni3_lzlog.py generated/oni3/game-x86
It can run before or after tools/patch_oni3_lifted.py.
"""
import re
import sys
from pathlib import Path

MARK = "ONI3-LZ-LOG"
CAP = 300

# ---- sub_006D1850: start of a stream -------------------------------------------------------------------
START_LOG = f"""    /* {MARK}-START */
    {{
        extern void void_log(const char *fmt, ...);
        static unsigned oni3_start_calls;
        if (oni3_start_calls < {CAP}u) {{
            ++oni3_start_calls;
            void_log("[oni3-cpk] 6D1850 #%u src=%08X magic=%08X size=%08X", oni3_start_calls, ecx,
                MEM32(ecx), MEM32(ecx + 4));
        }}
    }}
"""

# ---- sub_006D18A0: one step ----------------------------------------------------------------------------
STEP_ENTRY_LOG = f"""    /* {MARK}-STEP-ENTRY */
    {{
        extern void void_log(const char *fmt, ...);
        static unsigned oni3_step_calls;
        if (oni3_step_calls < {CAP}u) {{
            ++oni3_step_calls;
            void_log("[oni3-step] 6D18A0 #%u src=%08X dst=%08X want=%08X left=%08X mode=%u cont=%u", oni3_step_calls,
                ecx, edx, MEM32(esp + 4), MEM32(0x38CE2A4), MEM32(0x38D62AC), MEM32(0x38C6290));
        }}
    }}
"""


def step_exit_log(site):
    return f"""    /* {MARK}-STEP-EXIT-{site} */
    {{
        extern void void_log(const char *fmt, ...);
        static unsigned oni3_step_exit_{site};
        if (oni3_step_exit_{site} < {CAP}u) {{
            ++oni3_step_exit_{site};
            void_log("[oni3-step] 6D18A0 exit {site} eax=%08X left=%08X", eax, MEM32(0x38CE2A4));
        }}
    }}
"""


# (return text, site letter): A no bytes left, B bad mode, C first call (arg2=1), D continuation (arg2=0)
STEP_EXITS = (
    ("RECOMP_FLAGS_OUT(); esp += 8; { RECOMP_REGS_OUT(); return; } /* 0x006D18D4: ret 4 */", "A"),
    ("RECOMP_FLAGS_OUT(); esp += 8; { RECOMP_REGS_OUT(); return; } /* 0x006D18DB: ret 4 */", "B"),
    ("RECOMP_FLAGS_OUT(); esp += 8; { RECOMP_REGS_OUT(); return; } /* 0x006D18FA: ret 4 */", "D"),
    ("RECOMP_FLAGS_OUT(); esp += 8; { RECOMP_REGS_OUT(); return; } /* 0x006D1910: ret 4 */", "C"),
)

# ---- sub_006D1630: LZ core exit (the body is duplicated in four copies) ---------------------------------
LZ_ANCHOR = "    _flag_k = FK_CMP;\n    ebp = POP32_VAL(esp); /* 0x006D17D3: pop ebp */\n"
LZ_LOG = f"""    /* {MARK}-LZ */
    {{
        extern void void_log(const char *fmt, ...);
        static unsigned oni3_lz_calls;
        if (oni3_lz_calls < {CAP}u) {{
            ++oni3_lz_calls;
            void_log("[oni3-lz] 6D1630 #%u dst=%08X len=%08X src_left=%08X ring=%08X src=%08X first16=%08X %08X %08X %08X",
                oni3_lz_calls, ebp, eax, ebx, MEM32(0x38D72E4), MEM32(0x38D72C8),
                MEM32(ebp), MEM32(ebp + 4), MEM32(ebp + 8), MEM32(ebp + 12));
        }}
    }}
"""

# ---- sub_0058D2E0: packets that do not start with 'OIM3' ------------------------------------------------
BAD_LOG = f"""    /* {MARK}-BAD */
    {{
        extern void void_log(const char *fmt, ...);
        static unsigned oni3_bad_calls;
        uint32_t bad_pkt = MEM32(esp + 0x4);
        if (MEM32(bad_pkt) != 0x334D494Fu && oni3_bad_calls < 30u) {{
            ++oni3_bad_calls;
            void_log("[oni3-bad] 58D2E0 #%u pkt=%08X N=%u", oni3_bad_calls, bad_pkt, MEM8(bad_pkt + 0xB));
            for (uint32_t row = 0; row < 64u; row += 16u)
                void_log("[oni3-bad]   +%02X: %08X %08X %08X %08X", row, MEM32(bad_pkt + row),
                    MEM32(bad_pkt + row + 4), MEM32(bad_pkt + row + 8), MEM32(bad_pkt + row + 12));
        }}
    }}
"""


def find_file(root, address):
    needle = f"RECOMP_ENTER(0x{address:08X}u);\n\nL_{address:08X}:\n"
    for path in sorted(root.glob("game_*.c")):
        text = path.read_text(encoding="utf-8", errors="replace")
        if text.count(needle) == 1:
            return path, text, needle
    return None, None, needle


def patch_entry(root, address, block, tag):
    path, text, needle = find_file(root, address)
    if path is None:
        print(f"patch_oni3_lzlog: WARNING entry of {address:08X} not found ({tag})")
        return
    if f"{MARK}-{tag}" in text:
        print(f"{path.name}: {tag} already patched")
        return
    path.write_text(text.replace(needle, needle + block), encoding="utf-8")
    print(f"{path.name}: {tag} added at {address:08X}")


def patch_step_exits(root):
    path, text, _ = find_file(root, 0x006D18A0)
    if path is None:
        print("patch_oni3_lzlog: WARNING entry of 006D18A0 not found (STEP-EXIT)")
        return
    text = path.read_text(encoding="utf-8")
    start = text.find("RECOMP_ENTER(0x006D18A0u);")
    end = text.find("RECOMP_ENTER(", start + 10)
    body = text[start:end if end >= 0 else len(text)]
    if f"{MARK}-STEP-EXIT" in body:
        print(f"{path.name}: STEP-EXIT already patched")
        return
    added = 0
    for ret, site in STEP_EXITS:
        if body.count(ret) == 1:
            body = body.replace(ret, step_exit_log(site) + "    " + ret)
            added += 1
        else:
            print(f"patch_oni3_lzlog: WARNING return {site} of 006D18A0 not found exactly once")
    path.write_text(text[:start] + body + (text[end:] if end >= 0 else ""), encoding="utf-8")
    print(f"{path.name}: {added} exit logs added in 006D18A0")


def patch_lz_exit(root):
    path, text, _ = find_file(root, 0x006D1630)
    if path is None:
        print("patch_oni3_lzlog: WARNING entry of 006D1630 not found (LZ)")
        return
    text = path.read_text(encoding="utf-8")
    if f"{MARK}-LZ" in text:
        print(f"{path.name}: LZ already patched")
        return
    count = text.count(LZ_ANCHOR)
    if not count:
        print("patch_oni3_lzlog: WARNING no exit of 006D1630 found")
        return
    path.write_text(text.replace(LZ_ANCHOR, LZ_LOG + LZ_ANCHOR), encoding="utf-8")
    print(f"{path.name}: LZ exit log added in {count} copies")


def main():
    root = Path(sys.argv[1] if len(sys.argv) > 1 else "generated/oni3/game-x86")
    if not root.is_dir():
        raise SystemExit(f"patch_oni3_lzlog: {root} is not a directory")
    patch_entry(root, 0x006D1850, START_LOG, "START")
    patch_entry(root, 0x006D18A0, STEP_ENTRY_LOG, "STEP-ENTRY")
    patch_step_exits(root)
    patch_lz_exit(root)
    patch_entry(root, 0x0058D2E0, BAD_LOG, "BAD")


if __name__ == "__main__":
    main()
