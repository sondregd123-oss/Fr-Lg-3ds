#!/usr/bin/env python3
"""Build a complete source tree: pinned upstream + port patches + port.

    python tools/bootstrap.py              # -> build/upstream
    python tools/bootstrap.py --make -j8   # and build the 3DS objects there
    python tools/bootstrap.py --clean      # start again from the pinned commit

1. Reads upstream.lock and fetches exactly that commit of pret/pokefirered into
   build/upstream (a shallow fetch of one commit).
2. Applies patches/pokefirered/*.patch in order. The tree is reset to the
   pinned commit first whenever the patch set changed since the last run.
3. Places 3ds_port/ inside it.
4. With --make: builds the decomp tools (`make tools`), then the GBA ROM with
   the modern compiler (`make modern`), which generates every file the 3DS
   build reads (songs from MIDI, sound samples, map data, graphics) and checks
   the patched tree still builds for the GBA; then the 3DS objects
   (`make -C 3ds_port objs`). Run it from a shell where devkitARM, a host
   compiler and Python are available (on Windows, MSYS2's UCRT64 shell).

Set GIT to the git executable if it is not on PATH.

Adapted from Emerald 3DS's tools/bootstrap.py (Zallax and contributors,
https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0). Changes: retargeted
to pret/pokefirered; language staging, the builder and the tools overlay
removed; GIT environment variable; --make builds the GBA ROM to generate the
3DS build's inputs, and stops at the 3DS objects until the link exists.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OVERLAY = ["3ds_port"]
PATCH_DIR = ROOT / "patches" / "pokefirered"
MARKER_NAME = ".pokefirered3ds-patches"
GIT = os.environ.get("GIT", "git")


def run(cmd, cwd=None):
    print("+ " + " ".join(str(c) for c in cmd), flush=True)
    subprocess.run([str(c) for c in cmd], cwd=cwd, check=True)


def git_output(args, cwd) -> subprocess.CompletedProcess:
    return subprocess.run([GIT, *args], cwd=cwd, capture_output=True, text=True)


def patch_digest(patches: list[Path]) -> str:
    digest = hashlib.sha256()
    for p in patches:
        digest.update(p.name.encode())
        digest.update(p.read_bytes())
    return digest.hexdigest()


def fetch(tree: Path, repo: str, commit: str) -> None:
    tree.mkdir(parents=True, exist_ok=True)
    if not (tree / ".git").exists():
        run([GIT, "init", "-q"], cwd=tree)
        run([GIT, "remote", "add", "origin", repo], cwd=tree)
    # Keep upstream's LF line endings on Windows, as the decomp's tools expect.
    run([GIT, "config", "core.autocrlf", "false"], cwd=tree)
    run([GIT, "fetch", "-q", "--depth", "1", "origin", commit], cwd=tree)
    run([GIT, "checkout", "-q", "--force", "--detach", commit], cwd=tree)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dir", type=Path, default=ROOT / "build" / "upstream")
    ap.add_argument("--clean", action="store_true",
                    help="reset the tree to the pinned commit and remove untracked files first")
    ap.add_argument("--make", action="store_true", help="build the decomp tools afterwards")
    ap.add_argument("-j", "--jobs", type=int, default=4)
    args = ap.parse_args()

    lock = tomllib.loads((ROOT / "upstream.lock").read_text(encoding="utf-8"))
    repo, commit = lock["pokefirered"]["repository"], lock["pokefirered"]["commit"]
    tree = args.dir.resolve()
    patches = sorted(PATCH_DIR.glob("*.patch"))
    marker = tree / MARKER_NAME
    digest = patch_digest(patches)

    head = ""
    if (tree / ".git").exists():
        head = git_output(["rev-parse", "HEAD"], tree).stdout.strip()
    stale = not marker.exists() or marker.read_text().strip() != digest
    if args.clean or head != commit or stale:
        if head != commit:
            fetch(tree, repo, commit)
        run([GIT, "reset", "-q", "--hard", commit], cwd=tree)
        if args.clean:
            run([GIT, "clean", "-q", "-fdx"], cwd=tree)
        # Files a previous patch set created are untracked after the reset;
        # remove the ones these patches create so they apply again.
        for patch in patches:
            for line in patch.read_text(encoding="utf-8", errors="replace").splitlines():
                if line.startswith("+++ b/"):
                    created = tree / line[6:]
                    if created.exists() and git_output(
                            ["ls-files", "--error-unmatch", line[6:]], tree).returncode != 0:
                        created.unlink()
        for patch in patches:
            run([GIT, "apply", "--whitespace=nowarn", patch], cwd=tree)
        marker.write_text(digest + "\n")
    else:
        print("bootstrap: upstream %s with %d patches already in place" % (commit[:12], len(patches)))

    for name in OVERLAY:
        src = ROOT / name
        if src.exists():
            shutil.copytree(src, tree / name, dirs_exist_ok=True,
                            ignore=shutil.ignore_patterns("__pycache__", "*.pyc", "build", "dist"))
    shutil.copy2(ROOT / "upstream.lock", tree / "upstream.lock")
    print("bootstrap: tree ready at %s" % tree)

    if args.make:
        run(["make", "tools", "-j%d" % args.jobs], cwd=tree)
        run(["make", "modern", "-j%d" % args.jobs], cwd=tree)
        run(["make", "-C", "3ds_port", "objs", "-j%d" % args.jobs,
             "PYTHON=%s" % sys.executable], cwd=tree)
    return 0


if __name__ == "__main__":
    sys.exit(main())
