"""Where things are. Gate machinery: locked, changed only by a person."""

from __future__ import annotations

import os
import subprocess
import tomllib
from dataclasses import dataclass
from pathlib import Path

INFRA = 3  # exit code: MAME, the ROM set or the toolchain is missing, so the gate cannot judge the change


class InfraError(Exception):
    pass


def priority() -> int:
    """The Windows priority of the checks' processes: a gate's go before a worker's own, so that eight workers at once
    do not make a gate's timed steps late. Both stay under the owner's programs."""
    gate = "FOREMAN_GATE_CONTEXT" in os.environ or "FOREMAN_BASE_MERGE" in os.environ  # only foreman sets these
    return getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS" if gate else "IDLE_PRIORITY_CLASS", 0)


def tree() -> Path:
    """The checkout the command runs in (a foreman worktree, or the main working tree)."""
    here = Path.cwd().resolve()
    for d in (here, *here.parents):
        if (d / "pyproject.toml").is_file() and (d / "tools" / "ibtools").is_dir():
            return d
    raise InfraError("not inside an ibara checkout")


def main_tree() -> Path:
    """The main working tree, which holds the uncommitted local config, the corpus and the trace cache. A foreman
    worktree finds it through git, so the commands work the same for a gate and for a worker session."""
    root = os.environ.get("FOREMAN_REPO_ROOT")
    if root:
        return Path(root).resolve()
    here = tree()
    r = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=here,
                       capture_output=True, text=True)
    common = Path(r.stdout.strip()) if r.returncode == 0 and r.stdout.strip() else None
    return common.parent if common is not None and common.name == ".git" else here


@dataclass(frozen=True)
class Local:
    mame: Path
    romset: Path


def local() -> Local:
    path = main_tree() / "ibara.local.toml"
    if not path.is_file():
        raise InfraError(f"{path} is missing (copy ibara.local.example.toml)")
    data = tomllib.loads(path.read_text(encoding="utf-8"))
    cfg = Local(Path(data["mame"]), Path(data["romset"]))
    for p in (cfg.mame, cfg.romset):
        if not p.is_file():
            raise InfraError(f"{p} not found (ibara.local.toml)")
    return cfg


def cache_dir() -> Path:
    d = main_tree() / "corpus" / "traces"
    d.mkdir(parents=True, exist_ok=True)
    return d


# The games, by MAME's set names. Every set is a zip beside the one ibara.local.toml names.
GAMES = ("ibara", "ibarablk", "pinkswts")


def romset(game: str = "ibara") -> Path:
    """The game's ROM set: ibara.local.toml's for ibara, `<game>.zip` in the same folder for another."""
    cfg = local()
    if game == "ibara":
        return cfg.romset
    path = cfg.romset.parent / f"{game}.zip"
    if not path.is_file():
        raise InfraError(f"{path} not found (the {game} ROM set goes beside {cfg.romset.name})")
    return path


def rom_dir(game: str = "ibara") -> Path:
    """The ROM set unpacked, for the runner (files as MAME names them)."""
    return main_tree() / "corpus" / game
