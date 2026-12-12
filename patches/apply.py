#!/usr/bin/env python3
# Copyright (c) 2026 Evlers
# SPDX-License-Identifier: Apache-2.0

"""Apply, revert or report the patch series carried by this directory.

Every subdirectory holding ``NNNN-*.patch`` files is one series. The order in
``series`` decides what runs first; a directory missing from that file is
appended alphabetically. Series are independent: each one keeps its own
applied prefix, so a partly applied workspace resumes where it stopped.

Only git and the Python standard library are used, and every patch is read as
bytes with CRLF folded to LF, so the runner behaves the same on Linux, macOS
and Windows.

The runner stages what it applies, and the git index is its reference state.
A series that was applied by hand (plain ``git apply``) is still recognised
through the worktree, so it is never applied twice; ``status`` reports those
as ``worktree`` and they have to be staged before the runner can touch them.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

SERIES_FILE = "series"


def run_git(repo, *args, **kwargs):
    return subprocess.run(["git", "-C", str(repo), *args], **kwargs)


def read_order(here):
    order_file = here / SERIES_FILE
    if not order_file.is_file():
        return []
    order = []
    for line in order_file.read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            order.append(line)
    return order


def read_series(here):
    """Return [(name, [(patch_name, contents)])] in application order."""
    found = {}
    for directory in sorted(here.iterdir()):
        if not directory.is_dir() or directory.name.startswith("."):
            continue
        patches = sorted(directory.glob("[0-9]*.patch"))
        if not patches:
            continue
        # Git compares patches against LF blobs, so a CRLF checkout of this
        # repository must not change what the series contains.
        found[directory.name] = [
            (path.name, path.read_bytes().replace(b"\r\n", b"\n"))
            for path in patches
        ]

    order = read_order(here)
    unknown = [name for name in order if name not in found]
    if unknown:
        raise RuntimeError(
            f"{SERIES_FILE} lists unknown series: {', '.join(unknown)}")
    order += sorted(name for name in found if name not in order)
    return [(name, found[name]) for name in order]


def index_prefix(repo, patches, temp_dir):
    """Applied prefix according to the git index, checked on a throwaway copy.

    The copy is rewound patch by patch, so overlapping series are handled the
    same way ``git apply --reverse`` would handle them.
    """
    index = run_git(
        repo, "rev-parse", "--git-path", "index",
        check=True, stdout=subprocess.PIPE,
    ).stdout.rstrip(b"\r\n")
    temp_index = Path(temp_dir) / "index"
    shutil.copyfile(repo / os.fsdecode(index), temp_index)
    env = dict(os.environ, GIT_INDEX_FILE=str(temp_index))

    count = 0
    for number in range(len(patches), 0, -1):
        name, contents = patches[number - 1]
        result = run_git(
            repo, "apply", "--cached", "--reverse", "-",
            env=env, input=contents, capture_output=True,
        )
        if result.returncode == 0:
            if not count:
                count = number
        elif count:
            raise RuntimeError(
                f"Patch series was applied out of order or edited: {name}")

    # The series as a whole must match the tree it claims to patch, otherwise
    # the patches and the checkout have drifted apart.
    for name, contents in patches:
        result = run_git(
            repo, "apply", "--cached", "-", env=env,
            input=contents, stderr=subprocess.PIPE,
        )
        if result.returncode:
            detail = result.stderr.decode(errors="replace").strip()
            raise RuntimeError(
                f"Patch does not match the Zephyr index: {name}\n{detail}")
    return count


def worktree_prefix(repo, patches):
    """Applied prefix as seen in the worktree, for hand-applied series."""
    for count in range(len(patches), 0, -1):
        stream = b"".join(
            contents for _, contents in reversed(patches[:count]))
        result = run_git(
            repo, "apply", "--check", "--reverse", "-",
            input=stream, capture_output=True,
        )
        if result.returncode == 0:
            return count
    return 0


def series_state(repo, series):
    """Return [(name, patches, count, source)] without modifying anything."""
    state = []
    with tempfile.TemporaryDirectory(prefix="suniv-patch-") as temp_dir:
        for name, patches in series:
            source = "index"
            count = index_prefix(repo, patches, temp_dir)
            if count == 0:
                count = worktree_prefix(repo, patches)
                if count:
                    source = "worktree"
            state.append((name, patches, count, source))
    return state


def main():
    here = Path(__file__).resolve().parent
    default_dir = os.environ.get("ZEPHYR_BASE") or here.parents[1] / "zephyr"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "target", nargs="?", metavar="ZEPHYR_DIR",
        help="Zephyr checkout to patch (default: $ZEPHYR_BASE or ../zephyr)")
    parser.add_argument(
        "action", nargs="?", choices=("apply", "revert", "status"),
        help="what to do (default: apply)")
    parser.add_argument(
        "--series", action="append", metavar="NAME",
        help="limit the run to the named series (repeatable)")
    args = parser.parse_args()

    # ``apply.py status`` is the documented shorthand when the checkout is
    # implicit, so an action word in the first position means no directory.
    target, action = args.target, args.action
    if target in ("apply", "revert", "status"):
        if action:
            parser.error(f"action given twice: {target} {action}")
        action, target = target, None
    args.target, args.action = target, action or "apply"

    repo = Path(target).expanduser().resolve() if target else default_dir.resolve()

    try:
        root = run_git(repo, "rev-parse", "--show-toplevel", capture_output=True)
        if root.returncode or Path(
                os.fsdecode(root.stdout.rstrip(b"\r\n"))).resolve() != repo:
            raise RuntimeError(
                f"Expected the root of a Zephyr Git checkout: {repo}")

        series = read_series(here)
        if not series:
            raise RuntimeError(f"No patch files found under {here}")
        if args.series:
            unknown = set(args.series) - {name for name, _ in series}
            if unknown:
                raise RuntimeError(
                    f"Unknown series: {', '.join(sorted(unknown))}")
            series = [item for item in series if item[0] in args.series]

        state = series_state(repo, series)

        if args.action == "status":
            for name, patches, count, source in state:
                if count == len(patches):
                    note = "applied"
                elif count == 0:
                    note = "not applied"
                else:
                    note = "partially applied"
                if source == "worktree":
                    note += " (worktree, not staged)"
                print(f"{name:<16} {count}/{len(patches)}  {note}")
            return 0

        if args.action == "revert":
            state = list(reversed(state))

        for name, patches, count, source in state:
            if args.action == "apply":
                if source == "worktree":
                    if count:
                        print(f"{name}: already applied in the worktree; "
                              "git add the files to let the runner manage it")
                        continue
                    raise RuntimeError(
                        f"{name} is partially applied in the worktree; "
                        "stage or reset it before running the runner")
                if 0 < count < len(patches):
                    print(f"{name}: resuming after {count}/{len(patches)} patches")
                pending = patches[count:]
                options = ["--3way"]
                status = "applied"
            else:
                pending = list(reversed(patches[:count]))
                options = ["--reverse"] if source == "worktree" else [
                    "--3way", "--reverse"]
                status = "reverted"

            if not pending:
                print(f"{name}: already {status}")
            for patch_name, contents in pending:
                result = run_git(
                    repo, "apply", *options, "-", input=contents)
                if result.returncode:
                    raise RuntimeError(
                        f"Could not {args.action} {name}/{patch_name}. "
                        "Inspect git status before retrying.")
                print(f"{name}: {status} {patch_name}", flush=True)
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
