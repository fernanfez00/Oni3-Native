#!/usr/bin/env python3
"""Edit the «About» card of the downloaded launcher base: no Telegram button, port author shown.

The GitHub link and button come from app.github in android/port-oni3.json.
Run after copying the base into android/launcher. Safe to run twice; fails if the base changed.
"""
import sys
from pathlib import Path

TELEGRAM = ('        buttons.add(ui.button("Telegram", Ui.SECONDARY, () -> '
            'open("https://t.me/phys_winner_ports")));\n')
ANCHOR = "        card.addView(version);\n"
CREDIT = '        card.addView(ui.label("Creado por fernanfez00", 14, ui.text));\n'


def patch(text):
    if CREDIT in text and TELEGRAM not in text:
        return text
    for line in (TELEGRAM, ANCHOR):
        if text.count(line) != 1:
            raise SystemExit(f"patch_launcher_about: line not found exactly once: {line.strip()}")
    return text.replace(TELEGRAM, "").replace(ANCHOR, ANCHOR + CREDIT)


def main():
    base = Path(sys.argv[1] if len(sys.argv) > 1 else "android/launcher")
    found = list(base.rglob("port/launcher/LauncherActivity.java"))
    found = [p for p in found if "android" in p.relative_to(base).parts]
    if len(found) != 1:
        raise SystemExit(f"patch_launcher_about: expected one LauncherActivity.java in {base}, found {len(found)}")
    found[0].write_text(patch(found[0].read_text(encoding="utf-8")), encoding="utf-8")
    print(f"patched {found[0]}")


if __name__ == "__main__":
    main()
