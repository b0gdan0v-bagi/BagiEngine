"""
Whether the executables of a build folder were built from the sources of the working tree: ctest runs whatever is in the folder.

`runlog.py build` leaves a stamp `bagi-build.json` in the folder; `runlog.py test` and `CI/scripts/baseline_cache.py put` compare it
with the tree (tools/runlog/CLAUDE.md, "The build stamp"). The id of the build inputs is a digest of the path and blob hash of every
build input of the working tree, tracked or untracked and not ignored, checked-out submodules included, so it depends on content
and not on the commit. Nothing is written into the repository.

Build inputs: C, C++, Objective-C and assembly sources and headers, `.in`, `.cmake`, `CMakeLists.txt`, `CMakePresets.json`, the
Windows resource files, shader sources, `CI/meta_generator/` without its tests, and the gitlink of a submodule that is not checked
out. Left out, so a change of them alone does not make a folder stale: ignored files (`CMakeUserPresets.json`), cache variables given
on the command line, prebuilt libraries, sanitizer ignore lists, what a post-build step only copies (`THIRD_PARTY_NOTICES.md` and its
script), and everything read at run time (content, fixtures, tool scripts). Standard library only.
"""

from __future__ import annotations

import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "common"))
from bagi_files import write_atomic  # noqa: E402

STAMP_NAME = "bagi-build.json"
STAMP_FORMAT = 1
# The `targets` of a build that named none
ALL_TARGETS = "all"
# The test presets of CMakePresets.json that share the build folder of the preset without the suffix
TEST_PRESET_SUFFIXES = ("-all", "-fast", "-smoke", "-scenarios")
INPUT_SUFFIXES = frozenset(
    ".asm .c .cc .cpp .cxx .def .h .hh .hpp .hxx .in .inc .inl .ipp .m .manifest .mm .rc .s .cmake .glsl .slang .slangh".split()
)
INPUT_NAMES = frozenset(("CMakeLists.txt", "CMakePresets.json"))
GENERATOR = "CI/meta_generator/"
GENERATOR_TESTS = GENERATOR + "tests/"
GITLINK_MODE = "160000"
GIT_TIMEOUT_S = 60
# `git hash-object` takes its paths as arguments, and a command line has a length limit
HASH_BATCH = 100
# A hook sets these, and they would point every `git -C` at the hook's repository
GIT_LOCATION_VARIABLES = ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE")


def build_folder_name(preset):
    """The configure preset whose `build/` folder the test preset runs in."""
    for suffix in TEST_PRESET_SUFFIXES:
        if preset.endswith(suffix):
            return preset[: -len(suffix)]
    return preset


def is_build_input(path):
    """`path` is relative to the repository that holds it, with `/`."""
    if path.startswith(GENERATOR):
        return not path.startswith(GENERATOR_TESTS)
    name = path.rsplit("/", 1)[-1]
    return name in INPUT_NAMES or os.path.splitext(name)[1].lower() in INPUT_SUFFIXES


def _git(repo, *args):
    """The NUL or newline separated output of a git command; raises OSError or SubprocessError."""
    env = {key: value for key, value in os.environ.items() if key not in GIT_LOCATION_VARIABLES}
    done = subprocess.run(
        ["git", "--no-optional-locks", "-C", str(repo), *args],
        stdin=subprocess.DEVNULL,
        capture_output=True,
        env=env,
        timeout=GIT_TIMEOUT_S,
        check=True,
    )
    return done.stdout.decode("utf-8", errors="surrogateescape")


def _collect(repo, prefix, entries):
    for record in _git(repo, "ls-files", "-s", "-z").split("\0"):
        if not record:
            continue
        info, path = record.split("\t", 1)
        mode, blob = info.split(" ")[:2]
        if mode == GITLINK_MODE:
            if (repo / path / ".git").exists():
                _collect(repo / path, f"{prefix}{path}/", entries)
            else:
                entries[prefix + path] = blob
        elif is_build_input(path):
            entries[prefix + path] = blob

    # The index is right for every file the status does not name
    changed = []
    status = _git(repo, "status", "--porcelain", "-z", "--no-renames", "--untracked-files=all", "--ignore-submodules=all")
    for record in status.split("\0"):
        path = record[3:]
        if not path or not is_build_input(path):
            continue
        if (repo / path).is_file():
            changed.append(path)
        elif not (repo / path).exists():
            entries.pop(prefix + path, None)
    for start in range(0, len(changed), HASH_BATCH):
        batch = changed[start : start + HASH_BATCH]
        for path, blob in zip(batch, _git(repo, "hash-object", "--", *batch).split()):
            entries[prefix + path] = blob


def source_root(build_dir, current):
    """The repository that holds `build_dir`, whose sources its executables are of; `current` when it is in none."""
    try:
        return Path(_git(build_dir, "rev-parse", "--show-toplevel").strip())
    except (OSError, ValueError, subprocess.SubprocessError):
        return current


def inputs_id(root):
    """The id of the build inputs of the repository that holds `root`, or None when git cannot tell."""
    try:
        top = Path(_git(root, "rev-parse", "--show-toplevel").strip())
        entries = {}
        _collect(top, "", entries)
    except (OSError, ValueError, subprocess.SubprocessError):
        return None
    digest = hashlib.sha256()
    for path in sorted(entries):
        digest.update(f"{path}\0{entries[path]}\n".encode("utf-8", errors="surrogateescape"))
    return digest.hexdigest()


def read_stamp(build_dir):
    """The stamp of the folder, or None when it has none that can be read."""
    try:
        stamp = json.loads((Path(build_dir) / STAMP_NAME).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    if not isinstance(stamp, dict) or stamp.get("format") != STAMP_FORMAT:
        return None
    return stamp if {"inputs", "passed", "targets", "behind"} <= stamp.keys() else None


def next_stamp(old, inputs, passed, targets):
    """The stamp after a build of `targets` (empty: of everything) over `old`, the stamp before it (None: none, or cleaned).

    Targets add up while the inputs are equal; a target built at other inputs stays `behind` until it is named in a build that
    passed. A build of everything vouches for the whole folder.
    """
    built = set()
    behind = set()
    if old:
        behind = set(old["behind"])
        if old["inputs"] == inputs:
            built = set(old["targets"])
        else:
            behind |= set(old["targets"]) - {ALL_TARGETS}
    if passed:
        built |= set(targets) or {ALL_TARGETS}
        behind = behind - set(targets) if targets else set()
    return {"format": STAMP_FORMAT, "inputs": inputs, "passed": passed, "targets": sorted(built), "behind": sorted(behind - built)}


def write_stamp(build_dir, inputs, passed, targets, clean):
    """Record a build in `build_dir`. `targets` None: the build left nothing built (`--target clean`); `inputs` None: unknown.
    Both remove the stamp, as does `clean` with what the old stamp vouched for."""
    build_dir = Path(build_dir)
    path = build_dir / STAMP_NAME
    if inputs is None or targets is None:
        path.unlink(missing_ok=True)
        return
    if not build_dir.is_dir():
        return
    stamp = next_stamp(None if clean else read_stamp(build_dir), inputs, passed, targets)
    write_atomic(path, json.dumps(stamp))


def stale_reason(build_dir, root):
    """Why the executables of `build_dir` are not of the sources under `root`, or None when they are or the folder has no stamp."""
    if not (Path(build_dir) / STAMP_NAME).is_file():
        return None
    stamp = read_stamp(build_dir)
    if stamp is None:
        return "its build stamp cannot be read"
    if not stamp["passed"]:
        return "its last build failed"
    if stamp["inputs"] != inputs_id(root):
        return "the sources changed since its last build"
    if stamp["behind"]:
        return "not rebuilt since the sources changed: " + " ".join(stamp["behind"])
    return None
