"""Packs the Linux release's folder both ways: a tarball and a type-2 AppImage, each with its .sha256.

    python3 package.py STAGE OUT_DIR TOOLS_DIR VERSION

Run by packaging/linux/build.py --package inside the build container (Ubuntu 22.04, Python's standard library
alone), after packaging/make_release.cmake -DSYSTEM=linux has made STAGE: the program RoseGarden, recomplauncher.json,
README.txt, assets/, lang/ and licences/. To that folder this adds licences/AppImage-runtime.txt (the AppImage's
runtime is in the AppImage file; one folder serves both, so the tarball carries the text too), then writes to OUT_DIR:

    RoseGarden-<version>-linux-x86_64.tar.gz      the folder at the tarball's top (no folder around it), ustar,
                                                   RoseGarden 755 and everything else 644
    RoseGarden-<version>-linux-x86_64.AppImage    the same folder as the AppDir, with AppRun (a link to RoseGarden),
                                                   rose-garden.desktop, rose-garden.png and .DirIcon (a link to the
                                                   picture) at its root; made by appimagetool with the pinned runtime
    each one's .sha256                             `<sum>  <name>` and a line feed, as the Windows zip's

TOOLS_DIR holds what build.py fetched at pinned versions and checked by SHA-256 (its TOOLS): appimagetool, the
type-2 runtime and the runtime's licence texts. The times in both files are SOURCE_DATE_EPOCH's when it is set.
"""

from __future__ import annotations

import gzip
import hashlib
import math
import os
import shutil
import stat
import struct
import subprocess
import sys
import tarfile
import zlib
from pathlib import Path

APPIMAGE_EXTRAS = ("AppRun", "rose-garden.desktop", "rose-garden.png", ".DirIcon")
DESKTOP = """[Desktop Entry]
Type=Application
Name=Rose Garden
Comment=Cave's Ibara trilogy from your own arcade ROM sets
Exec=RoseGarden
Icon=rose-garden
Categories=Game;ArcadeGame;
Terminal=false
"""
# The runtime's licence and those of what it links statically (its LICENSE names them; type2-runtime's
# scripts/common/install-dependencies.sh and chroot_build.sh at the pinned tag give the versions: libfuse 3.15.0,
# squashfuse 0.5.2, and musl, zstd and zlib of Alpine 3.21).
RUNTIME_TEXTS = (
    ("the AppImage type-2 runtime (https://github.com/AppImage/type2-runtime, release 20251108)",
     "type2-runtime.LICENSE"),
    ("musl libc 1.2.5 (https://musl.libc.org)", "musl.COPYRIGHT"),
    ("squashfuse 0.5.2 (https://github.com/vasi/squashfuse)", "squashfuse.LICENSE"),
    ("Zstandard 1.5.6 (https://github.com/facebook/zstd)", "zstd.LICENSE"),
    ("zlib 1.3.1 (https://zlib.net)", "zlib.LICENSE"),
    ("libfuse 3.15.0 (https://github.com/libfuse/libfuse), under the GNU Lesser General Public License 2.1; its "
     "source, and the runtime's, are at those addresses", "libfuse.LGPL2.txt"),
)


def epoch() -> int:
    v = os.environ.get("SOURCE_DATE_EPOCH", "")
    return int(v) if v.isdigit() else int(Path(sys.argv[1]).stat().st_mtime)


def runtime_licences(stage: Path, tools: Path) -> None:
    parts = ["The AppImage file (RoseGarden-<version>-linux-x86_64.AppImage) starts with the AppImage type-2 runtime,\n"
             "which mounts or unpacks the rest of the file. Rose Garden's own program does not contain it; the\n"
             "tarball holds this text only because both are packed from one folder. The runtime contains, linked\n"
             "statically, the parts below; each one's licence follows.\n"]
    for what, name in RUNTIME_TEXTS:
        text = (tools / name).read_text(encoding="utf-8")
        parts.append(f"\n{'=' * 78}\n{what}\n{'=' * 78}\n\n{text.strip()}\n")
    (stage / "licences" / "AppImage-runtime.txt").write_text("".join(parts), encoding="utf-8", newline="\n")


def icon(size: int = 256, sub: int = 3, inset: float = 0.0) -> bytes:
    """The AppImage's icon: a rose curve (r = cos 4θ, eight petals) in the menus' crimson and pale rose on their deep
    navy, in a rounded square: the program's own drawing, nothing of the games'. `sub`: samples a side of each pixel
    (the Mac's icon, packaging/macos/icon.py, takes fewer at its largest sizes); `inset`: the clear margin around the
    square, a share of the side on each edge (the Mac's icons keep one)."""
    navy, crimson, rose, gold = (0x0a, 0x0e, 0x22), (0x9e, 0x1b, 0x32), (0xf3, 0xd8, 0xde), (0xe3, 0xb4, 0x5c)
    rows = []
    body = size * (1 - 2 * inset)
    c, radius, corner = (size - 1) / 2, body * 0.40, body * 0.18
    for y in range(size):
        row = bytearray([0])
        for x in range(size):
            acc = [0.0, 0.0, 0.0, 0.0]
            for sy in range(sub):
                for sx in range(sub):
                    px, py = x + (sx + 0.5) / sub - 0.5, y + (sy + 0.5) / sub - 0.5
                    # The rounded square.
                    qx, qy = max(abs(px - c) - (body / 2 - corner), 0), max(abs(py - c) - (body / 2 - corner), 0)
                    if qx * qx + qy * qy > corner * corner:
                        continue
                    dx, dy = px - c, py - c
                    r, th = math.hypot(dx, dy) / radius, math.atan2(dy, dx) + math.pi / 8
                    petal = abs(math.cos(4 * th))
                    col = navy
                    if r < 0.16:
                        col = gold
                    elif r <= petal:
                        # Lighter toward each petal's tip.
                        t = min(1.0, r / max(petal, 1e-6))
                        col = tuple(int(crimson[i] + (rose[i] - crimson[i]) * t ** 3 * 0.55) for i in range(3))
                    elif r <= petal + 0.035:
                        col = rose
                    for i in range(3):
                        acc[i] += col[i]
                    acc[3] += 255
            n = sub * sub
            a = acc[3] / n
            row += bytes(int(acc[i] / max(acc[3] / 255, 1e-6)) if a else 0 for i in range(3)) + bytes([int(a)])
        rows.append(bytes(row))

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))


def tarball(stage: Path, out: Path, when: int) -> None:
    def info(path: Path, rel: str) -> tarfile.TarInfo:
        t = tarfile.TarInfo(rel)
        t.mtime, t.uid, t.gid, t.uname, t.gname = when, 0, 0, "", ""
        if path.is_dir():
            t.type, t.mode = tarfile.DIRTYPE, 0o755
        else:
            t.size, t.mode = path.stat().st_size, 0o755 if rel == "RoseGarden" else 0o644
        return t

    with open(out, "wb") as raw, \
            gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=when, compresslevel=9) as gz, \
            tarfile.open(fileobj=gz, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        for path in sorted(stage.rglob("*"), key=lambda p: p.relative_to(stage).as_posix()):
            rel = path.relative_to(stage).as_posix()
            if path.is_symlink():
                raise SystemExit(f"{rel}: the release's folder holds a link")
            t = info(path, rel)
            if path.is_dir():
                tar.addfile(t)
            else:
                with open(path, "rb") as f:
                    tar.addfile(t, f)


def appimage(stage: Path, out: Path, tools: Path, work: Path, when: int) -> None:
    appdir = work / "RoseGarden.AppDir"
    shutil.rmtree(appdir, ignore_errors=True)
    shutil.copytree(stage, appdir, symlinks=True)
    (appdir / "AppRun").symlink_to("RoseGarden")
    (appdir / "rose-garden.desktop").write_text(DESKTOP, encoding="utf-8", newline="\n")
    (appdir / "rose-garden.png").write_bytes(icon())
    (appdir / ".DirIcon").symlink_to("rose-garden.png")
    for p in appdir.rglob("*"):
        if not p.is_symlink():
            os.chmod(p, 0o755 if p.is_dir() or (p.name == "RoseGarden" and p.parent == appdir) else 0o644)
        os.utime(p, (when, when), follow_symlinks=False)
    tool = work / "appimagetool"
    shutil.copyfile(tools / "appimagetool-x86_64.AppImage", tool)
    tool.chmod(0o755)
    env = {**os.environ, "ARCH": "x86_64", "APPIMAGE_EXTRACT_AND_RUN": "1", "SOURCE_DATE_EPOCH": str(when)}
    for k in ("GITHUB_ACTIONS", "GITHUB_REPOSITORY", "UPDATE_INFORMATION"):  # no update information in the file
        env.pop(k, None)
    out.unlink(missing_ok=True)
    r = subprocess.run([str(tool), "--no-appstream", "--runtime-file", str(tools / "runtime-x86_64"), str(appdir),
                        str(out)], env=env, cwd=work)
    if r.returncode != 0 or not out.is_file():
        raise SystemExit(f"appimagetool ended with {r.returncode}")
    out.chmod(0o755)


def sha256_line(path: Path) -> None:
    h = hashlib.sha256(path.read_bytes()).hexdigest()
    Path(f"{path}.sha256").write_bytes(f"{h}  {path.name}\n".encode())


def main() -> int:
    if len(sys.argv) != 5:
        print(__doc__)
        return 2
    stage, out_dir, tools, version = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4]
    if not (stage / "RoseGarden").is_file():
        print(f"{stage} holds no RoseGarden: make_release.cmake -DSYSTEM=linux makes it", file=sys.stderr)
        return 1
    when = epoch()
    runtime_licences(stage, tools)
    os.chmod(stage / "RoseGarden", stat.S_IRWXU | stat.S_IRGRP | stat.S_IXGRP | stat.S_IROTH | stat.S_IXOTH)
    base = f"RoseGarden-{version}-linux-x86_64"
    tgz, app = out_dir / f"{base}.tar.gz", out_dir / f"{base}.AppImage"
    for p in (tgz, app, Path(f"{tgz}.sha256"), Path(f"{app}.sha256")):
        p.unlink(missing_ok=True)
    tarball(stage, tgz, when)
    work = Path("/tmp/rosegarden-appimage")
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    appimage(stage, app, tools, work, when)
    shutil.rmtree(work, ignore_errors=True)
    for p in (tgz, app):
        sha256_line(p)
        print(f"{p.name}  {p.stat().st_size} bytes  sha256 {Path(f'{p}.sha256').read_text().split()[0]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
