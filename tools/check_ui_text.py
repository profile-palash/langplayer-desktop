#!/usr/bin/env python3
"""Fail when on-screen text uses a banned technical word.

Scans qsTr()/tr() strings in qml/ and src/. Search keywords and file
filters are not shown as sentences, and a short reviewed exception list
covers names that must stay.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BANNED = [
    r"\bplugins?\b",
    r"\bproviders?\b",
    r"\bpacks?\b",
    r"\bpackages?\b",
    r"\bchecksums?\b",
    r"\bcues?\b",
    r"\bpython\b",
    r"\bcache[sd]?\b",
    r"\bmib\b",
    r"\blibmpv\b",
    r"\bmpv\b",
    r"\btranscri\w*",
    r"\basr\b",
    r"\btokens?\b",
    r"\bhardware\b",
    r"\bmkv\b",
    r"\bplayhead\b",
    r"\bchunk\w*",
    r"\(s\)",
]
# Reviewed exceptions: exact strings that may keep a banned word.
EXCEPTIONS = {
    # File dialog filters list file endings, not words for the user.
    "Videos (*.mkv *.mp4 *.webm *.mov *.m4v *.avi *.ts *.m2ts *.mka *.mp3 *.flac *.ogg *.opus)",
}
STRING = re.compile(r'\b(?:qsTr|tr|QT_TRANSLATE_NOOP|QT_TR_NOOP)\(\s*"((?:[^"\\]|\\.)*)"')


def main() -> int:
    problems = []
    files = sorted((ROOT / "qml").glob("*.qml")) + sorted((ROOT / "src").glob("*.cpp"))
    for path in files:
        text = path.read_text(encoding="utf-8")
        for match in STRING.finditer(text):
            value = match.group(1)
            if value in EXCEPTIONS:
                continue
            for pattern in BANNED:
                # "(s)" is the plural form; "(S)" is a keyboard shortcut.
                flags = 0 if pattern == r"\(s\)" else re.IGNORECASE
                if re.search(pattern, value, flags):
                    line = text.count("\n", 0, match.start()) + 1
                    problems.append(f"{path.relative_to(ROOT)}:{line}: {value}")
                    break
    if problems:
        print("On-screen text uses technical words:")
        print("\n".join(problems))
        return 1
    print("On-screen text is plain.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
