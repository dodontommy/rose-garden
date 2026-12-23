"""Attaches release files and their sums to the version's draft release on GitHub, making the draft if there is none.

    python3 packaging/publish_release.py TAG VERSION FILE...

Run by .github/workflows/release.yml once for the Windows zip, once for the Linux tarball and AppImage and once for the
two Mac zips, one run at a time (the jobs share a concurrency group): whichever comes first makes the draft, the others
add to it. Each FILE must
have its .sha256 beside it, the one line `<sum>  <name>` and a line feed, its sum the file's own; both are attached
(an attachment of the same name is replaced). Then the release notes are written again: docs/release-notes/VERSION.md
when there is one (else a line for each system's files), and every .sha256 the release holds, so they list every
file and its sum. A release that is already published is never touched. Needs the GitHub
CLI (gh) with GH_TOKEN, and Python's standard library.
"""

from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

# The notes' words for players, one file a version (<version>.md); a version with none gets the lines below.
RELEASE_NOTES = Path(__file__).resolve().parent.parent / "docs" / "release-notes"

# What each system's files are, for the notes.
ABOUT = (
    ("-windows-x64.zip", "Windows (x64): unzip anywhere and start RoseGarden.exe."),
    ("-linux-x86_64.tar.gz", "Linux (x86_64): unpack the tarball into a folder and start ./RoseGarden."),
    ("-linux-x86_64.AppImage", "Linux (x86_64), one file: the same program as an AppImage (type 2)."),
    ("-macos-arm64.zip", "macOS 13 or newer on Apple Silicon (M1 and newer): unzip and open RoseGarden.app. It is "
                         "signed but not notarized: the first time, Control-click it and choose Open."),
    ("-macos-x64.zip", "macOS 13 or newer on an Intel Mac: the same app, built for Intel."),
)


def gh(*args: str, check: bool = True) -> subprocess.CompletedProcess:
    r = subprocess.run(["gh", *args], capture_output=True, text=True)
    if check and r.returncode != 0:
        raise SystemExit(f"gh {' '.join(args[:2])} failed: {r.stderr.strip()}")
    return r


def checked(file: Path) -> Path:
    sums = file.with_name(file.name + ".sha256")
    if not file.is_file() or not sums.is_file():
        raise SystemExit(f"{file} or its .sha256 is not there")
    want = f"{hashlib.sha256(file.read_bytes()).hexdigest()}  {file.name}\n".encode()
    if sums.read_bytes() != want:
        raise SystemExit(f"{sums.name} is not the one line `<sum>  {file.name}` with the file's sum")
    return sums


def notes(tag: str, version: str) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        gh("release", "download", tag, "--pattern", "*.sha256", "--dir", tmp, "--clobber")
        lines = {}
        for f in sorted(Path(tmp).glob("*.sha256")):
            text = f.read_text(encoding="utf-8").split()
            if len(text) == 2:
                lines[text[1]] = text[0]
    written = RELEASE_NOTES / f"{version}.md"
    if written.is_file():
        # The version's own words for players (docs/release-notes), then the files.
        out = [written.read_text(encoding="utf-8").strip()]
    else:
        out = [f"Rose Garden {version}. README.txt in each download says which ROM sets it takes and where its files "
               "go. No game data is included.", ""]
        for tail, about in ABOUT:
            if any(n.endswith(tail) for n in lines):
                out.append(f"- {about}")
    out += ["", "Files and their SHA-256:", ""]
    out += [f"    {name}  SHA-256 {sha}" for name, sha in sorted(lines.items())]
    return "\n".join(out) + "\n"


def main() -> int:
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    tag, version = sys.argv[1], sys.argv[2]
    files = [Path(f) for f in sys.argv[3:]]
    attach = [str(p) for f in files for p in (f, checked(f))]
    r = gh("release", "view", tag, "--json", "isDraft", check=False)
    if r.returncode != 0:
        print(f"making the draft release {tag}")
        gh("release", "create", tag, "--draft", "--title", f"Rose Garden {version}", "--notes", "", *attach)
    else:
        if not json.loads(r.stdout).get("isDraft"):
            raise SystemExit(f"the release {tag} is already published: nothing is attached to it")
        print(f"adding to the draft release {tag}")
        gh("release", "upload", tag, "--clobber", *attach)
    text = notes(tag, version)
    with tempfile.NamedTemporaryFile("w", suffix=".md", delete=False, encoding="utf-8") as f:
        f.write(text)
    gh("release", "edit", tag, "--notes-file", f.name)
    Path(f.name).unlink()
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
