#!/usr/bin/env python3
"""Onimusha 3: patch the lifted C so that a full command pool does not take the game down.

sub_0058D2E0 (the GS-like packet/command handler) asks sub_0058BFB0 for N consecutive 0x20-byte entries,
N being the byte at packet+0xB. The pool holds 192 entries, so a packet that asks for more (the crash log
had 0xCF = 207, in the middle of title_j.ldt image data) makes it return 0, and the handler then writes
through that 0 (guest VA 0x10). Two edits, both in game_0113.c:

  1. at the entry of sub_0058D2E0: log the packet pointer, its first 16 bytes, N and the other arguments
     (the first 120 calls, and every call whose N exceeds the pool), so the packet that breaks the walk
     can be found in the log;
  2. right after the allocator result is stored: when it is 0, log it and leave through the function's
     own epilogue (L_0058DACA returns *(node+0x10), which is that 0) instead of dereferencing it.

Usage: python tools/patch_oni3_lifted.py generated/oni3/game-x86     (idempotent)
"""
import re
import sys
from pathlib import Path

MARK = "ONI3-POOL-GUARD"

ENTRY_LOG = f"""    /* {MARK}: entry log */
    {{
        extern void void_log(const char *fmt, ...);
        static unsigned oni3_calls;
        uint32_t pkt = MEM32(esp + 0x4), n = MEM8(pkt + 0xB);
        if (oni3_calls < 120u || n > 192u) {{
            ++oni3_calls;
            void_log("[oni3] 58D2E0 #%u pkt=%08X N=%u hdr=%08X %08X %08X %08X args=%08X %08X %08X ctx=%08X ret=%08X",
                oni3_calls, pkt, n, MEM32(pkt), MEM32(pkt + 4), MEM32(pkt + 8), MEM32(pkt + 12),
                MEM32(esp + 0x8), MEM32(esp + 0xC), MEM32(esp + 0x10), ecx, MEM32(esp));
        }}
    }}
"""

STORE_ANCHOR = "    MEM32(eax) = esi; /* 0x0058D57B: mov dword ptr [eax], esi */\n"
STORE_GUARD = f"""    if (esi == 0u) {{   /* {MARK}: no run of N free entries in the 192-entry pool */
        extern void void_log(const char *fmt, ...);
        static unsigned oni3_failures;
        if (oni3_failures++ < 40u)
            void_log("[oni3] pool allocation failed (#%u): N=%u pkt=%08X node=%08X ctx=%08X; packet skipped",
                oni3_failures, MEM32(esp + 0x2C), MEM32(esp + 0x4C), MEM32(esp + 0x28), MEM32(esp + 0x18));
        goto L_0058DACA;
    }}
"""


CPK_MARK = "ONI3-CPK-LOG"
# one-shot unpack, stream start, stream step, shared LZ core
CPK_FUNCS = (0x006D1800, 0x006D1850, 0x006D18A0, 0x006D1630)


def cpk_log(address):
    tag = f"{address:06X}"
    return f"""    /* {CPK_MARK}-{tag}: registers and arguments of the CPK unpacker */
    {{
        extern void void_log(const char *fmt, ...);
        static unsigned oni3_calls_{tag};
        if (oni3_calls_{tag} < 120u) {{
            ++oni3_calls_{tag};
            void_log("[oni3] CPK {tag} #%u ecx=%08X edx=%08X arg1=%08X arg2=%08X",
                oni3_calls_{tag}, ecx, edx, MEM32(esp + 4), MEM32(esp + 8));
        }}
    }}
"""


def add_cpk_log(root):
    """Log at the entry of each unpacker function; a missing one is reported."""
    for address in CPK_FUNCS:
        entry = f"RECOMP_ENTER(0x{address:08X}u);\n\nL_{address:08X}:\n"
        mark = f"{CPK_MARK}-{address:06X}"
        for path in sorted(root.glob("game_*.c")):
            text = path.read_text(encoding="utf-8", errors="replace")
            if entry in text:
                if mark not in text:
                    path.write_text(text.replace(entry, entry + cpk_log(address)), encoding="utf-8")
                    print(f"{path.name}: CPK log added at {address:08X}")
                break
        else:
            print(f"patch_oni3_lifted: WARNING entry of {address:08X} not found")


def function_span(text, pos):
    """The lifted function that contains text[pos]: from its RECOMP_ENTER to the next one."""
    start = text.rfind("RECOMP_ENTER(", 0, pos)
    end = text.find("RECOMP_ENTER(", pos)
    return start, len(text) if end < 0 else end


def park_idle_thread(root):
    """sub_006D1EC0 is an empty endless loop: put it to sleep on every turn (see android/host/threads.c)."""
    entry = "RECOMP_ENTER(0x006D1EC0u);\n\nL_006D1EC0:\n"
    block = ("    /* ONI3-IDLE-PARK */\n    {\n        extern void oni3_idle_park(void);\n"
             "        RECOMP_REGS_OUT(); oni3_idle_park(); RECOMP_REGS_IN();\n    }\n")
    for path in sorted(root.glob("game_*.c")):
        text = path.read_text(encoding="utf-8", errors="replace")
        if text.count(entry) == 1:
            if "ONI3-IDLE-PARK" not in text:
                path.write_text(text.replace(entry, entry + block), encoding="utf-8")
            print(f"{path.name}: idle thread parked")
            return
    raise SystemExit("patch_oni3_lifted: idle loop sub_006D1EC0 not found")


def main():
    root = Path(sys.argv[1] if len(sys.argv) > 1 else "generated/oni3/game-x86")
    park_idle_thread(root)
    add_cpk_log(root)
    target = None
    for path in sorted(root.glob("game_*.c")):
        if "RECOMP_ENTER(0x0058D2E0u)" in path.read_text(encoding="utf-8", errors="replace"):
            target = path
            break
    if target is None:
        raise SystemExit(f"patch_oni3_lifted: sub_0058D2E0 not found under {root}")
    text = target.read_text(encoding="utf-8")
    if MARK in text:
        print(f"{target.name}: already patched")
        return

    # 1. entry log, only in the function that starts at 0x0058D2E0
    entry = "RECOMP_ENTER(0x0058D2E0u);\n\nL_0058D2E0:\n"
    if text.count(entry) != 1:
        raise SystemExit("patch_oni3_lifted: entry of sub_0058D2E0 not found exactly once")
    text = text.replace(entry, entry + ENTRY_LOG)

    # 2. allocation guard in every copy that has the epilogue label in the same function
    patched = skipped = 0
    pos = 0
    out = []
    for match in re.finditer(re.escape(STORE_ANCHOR), text):
        start, end = function_span(text, match.start())
        if "L_0058DACA:" in text[start:end]:
            patched += 1
        else:
            skipped += 1
    if not patched:
        raise SystemExit("patch_oni3_lifted: no allocation site with an epilogue label found")
    pieces = []
    last = 0
    for match in re.finditer(re.escape(STORE_ANCHOR), text):
        start, end = function_span(text, match.start())
        pieces.append(text[last:match.end()])
        if "L_0058DACA:" in text[start:end]:
            pieces.append(STORE_GUARD)
        last = match.end()
    pieces.append(text[last:])
    target.write_text("".join(pieces), encoding="utf-8")
    print(f"{target.name}: entry log added, allocation guard in {patched} copies ({skipped} skipped)")


if __name__ == "__main__":
    main()
