#!/usr/bin/env python3
"""The command of a web build target of BagiTodo's page Builds: build a target of `web/targets.json` for the browser in this folder and
leave the package as one tar, which BagiTodo keeps on the machine.

    python3 <engine>/tools/web/web_target.py --target mahjong-web              # build/web-target/mahjong-web.tar
    python3 <engine>/tools/web/web_target.py --target mahjong-web --dry-run    # print the plan; nothing is run or written

Run in the root of the project (the engine, or a game that carries it); `--root` names another folder. It builds that folder as it is:
no fetch and no checkout of its own (`build_and_deploy.py --target` is the one that fetches and deploys). `DEPLOY.md` says which
Emscripten SDK it takes and what the build leaves.

Exit codes: 0 ok, 1 a failure (one `error:` line), 2 a bad argument. The last line is `BUILD_VERSION=<commit count>-<short sha>`.
Standard library only, Python 3.10+.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Callable, Mapping, NamedTuple, Sequence

TOOLS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS_DIR))
sys.path.insert(0, str(TOOLS_DIR.parent / "alltests"))
sys.path.insert(0, str(TOOLS_DIR.parents[1] / "CI" / "scripts"))

import alltests  # noqa: E402
import alltests_results  # noqa: E402
import build_and_deploy  # noqa: E402
import deploy_targets  # noqa: E402
import publish_gate  # noqa: E402
import setup_emsdk  # noqa: E402
import site_upload  # noqa: E402

# Inside build/, which every project ignores and the gate of a publish leaves out of the tree's state
OUTPUT_FOLDER = Path("build") / "web-target"
DIST_SUFFIX = "-dist"
TAR_SUFFIX = ".tar"
PARTIAL_SUFFIX = ".partial"
SDK_PYTHONS = "python/*/bin/python3"
SDK_PYTHON_VARIABLE = "EMSDK_PYTHON"
EXIT_OK = 0
EXIT_FAIL = 1


class WebTargetError(Exception):
    """The target cannot be built; the message names what."""


class Sdk(NamedTuple):
    folder: Path
    # The toolchain file the configure is given over the preset's own (None: the preset's finds this SDK)
    toolchain: Path | None
    # The script that installs the SDK first (None: it is installed)
    setup: Path | None
    note: str


class Outputs(NamedTuple):
    dist: Path
    tar: Path
    # The tar while it is written, so a file under the tar's name is always a whole one
    partial: Path


def outputs(root: Path, name: str) -> Outputs:
    folder = root / OUTPUT_FOLDER
    tar = folder / f"{name}{TAR_SUFFIX}"
    return Outputs(folder / f"{name}{DIST_SUFFIX}", tar, tar.with_name(tar.name + PARTIAL_SUFFIX))


def shared_sdk_problem(engine: Path, shared: Path) -> str:
    """Why the SDK folder `shared` of another checkout cannot serve `engine`, or "" when it can: it has to be a checkout of its own,
    at the commit `engine` records for external/emsdk, with the pinned SDK installed."""
    if not (shared / ".git").exists():
        # Without it git would answer for the repository around the folder
        return f"{shared} is no checkout of the SDK"
    path = build_and_deploy.EMSDK_RELATIVE.as_posix()
    # The record of the commit, not the folder: the submodule of `engine` may be empty
    entry = alltests_results.git(engine, "ls-tree", "HEAD", path).split()
    if len(entry) < 3 or entry[1] != "commit":
        return f"{engine} records no commit for {path}"
    head = alltests_results.git(shared, "rev-parse", "HEAD")
    if head != entry[2]:
        return f"{shared} is at {head[:12]}, this engine records {entry[2][:12]}"
    if not setup_emsdk.is_installed(shared, setup_emsdk.EMSDK_VERSION):
        return f"the SDK {setup_emsdk.EMSDK_VERSION} is not installed in {shared}"
    return ""


def choose_sdk(root: Path, engine: Path, main: Path) -> Sdk:
    """The SDK of this folder when it is installed; else the one of the main checkout `main` when it fits; else this folder's after
    setup_emsdk.py. Nothing is ever linked into either external/emsdk: BagiTodo cleans every submodule of its worktree
    (`git clean -ffdx`), which through a link would delete the installed SDK of the owner."""
    version = setup_emsdk.EMSDK_VERSION
    own = engine / build_and_deploy.EMSDK_RELATIVE
    if setup_emsdk.is_installed(own, version):
        return Sdk(own, None, None, f"Emscripten SDK {version}: this folder's, {own}")
    why = "this folder is the main checkout"
    if main != root:
        shared = main / own.relative_to(root)
        why = shared_sdk_problem(engine, shared)
        if not why:
            return Sdk(shared, shared / build_and_deploy.SDK_FILES[0], None, f"Emscripten SDK {version}: the main checkout's, {shared}")
    setup = engine / build_and_deploy.SETUP_EMSDK_SCRIPT
    return Sdk(own, None, setup, f"Emscripten SDK {version}: not installed in {own} ({why}), so {setup.name} installs it there (about 2 GB)")


def sdk_environment(sdk: Sdk, environ: Mapping[str, str]) -> dict[str, str]:
    """The environment of the configure and the build: the SDK's own Python when it has one, so emcc runs under the Python the SDK
    came with and not under whatever `python3` the caller's PATH starts with."""
    pythons = sorted(sdk.folder.glob(SDK_PYTHONS))
    if not pythons:
        return dict(environ)
    print(f"{SDK_PYTHON_VARIABLE}={pythons[-1]}", flush=True)
    return {**environ, SDK_PYTHON_VARIABLE: str(pythons[-1])}


def uncommitted(root: Path) -> list[str]:
    """What the build takes that no commit holds. Read before the venvs are linked: a linked engine/.venv can show as a change of the
    submodule."""
    return alltests_results.uncommitted(root, [root / "build", *(root / folder for folder in alltests.VENV_FOLDERS)])


def build_commands(root: Path, engine: Path, target: deploy_targets.Target, sdk: Sdk, commits: bool) -> list[list[str]]:
    """Configure, build, package."""
    configure = ["cmake", "--preset", target.preset]
    if sdk.toolchain:
        # The command line wins over the preset's toolchainFile
        configure.append(f"-DCMAKE_TOOLCHAIN_FILE={sdk.toolchain}")
    package = build_and_deploy.package_command(root, target.preset, target.game, root / build_and_deploy.output_folder(target.preset),
                                               outputs(root, target.name).dist, engine / "tools" / "web", commits=commits)
    return [configure, ["cmake", "--build", "--preset", target.preset, "--target", target.game], package]


def run_step(command: list[str], root: Path, environ: Mapping[str, str], runner: Callable[..., subprocess.CompletedProcess]) -> None:
    shown = build_and_deploy.format_command(command)
    print(f"+ ({root}) {shown}", flush=True)
    try:
        code = runner(command, cwd=root, env=dict(environ), check=False).returncode
    except OSError as error:
        raise WebTargetError(f"cannot start {command[0]}: {error}") from None
    if code != 0:
        raise WebTargetError(f"{shown} failed with exit code {code} (the lines above)")


def uncommitted_line(changed: list[str]) -> str:
    more = f" and {len(changed) - alltests_results.CHANGES_SHOWN} more" if len(changed) > alltests_results.CHANGES_SHOWN else ""
    return (f"uncommitted changes ({'; '.join(changed[:alltests_results.CHANGES_SHOWN])}{more}): the package records no commits, "
            "so it cannot be published")


def build(root: Path, engine: Path, target: deploy_targets.Target, runner: Callable[..., subprocess.CompletedProcess],
          environ: Mapping[str, str], dry_run: bool) -> None:
    """The package of `target` built from `root` and written as one tar. A failed step leaves no tar, an earlier one included. A dry
    run prints the same decisions and commands."""
    out = outputs(root, target.name)
    if dry_run:
        print(f"dry run: {out.tar} and {out.dist} of an earlier run would be removed first", flush=True)
    else:
        out.tar.unlink(missing_ok=True)
        out.partial.unlink(missing_ok=True)
        if out.dist.exists():
            shutil.rmtree(out.dist)
    changed = uncommitted(root)
    if changed:
        print(uncommitted_line(changed), flush=True)
    main = site_upload.main_checkout(root).resolve()
    sdk = choose_sdk(root, engine, main)
    print(sdk.note, flush=True)
    if main != root:
        if dry_run:
            print(f"dry run: the venvs of {main} would be linked into {root} where it has none", flush=True)
        else:
            alltests.link_venvs(main, root)
    setup = [sys.executable, str(sdk.setup)] if sdk.setup else None
    if dry_run:
        if setup:
            print(f"+ ({root}) {build_and_deploy.format_command(setup)}", flush=True)
        sdk_environment(sdk, environ)
        for command in build_commands(root, engine, target, sdk, not changed):
            print(f"+ ({root}) {build_and_deploy.format_command(command)}", flush=True)
        print(f"dry run: the files of {out.dist} would be written as {out.tar}", flush=True)
        return
    if setup:
        run_step(setup, root, environ, runner)
    # After the setup: the SDK has its Python only once it is installed
    sdk_environ = sdk_environment(sdk, environ)
    configure, compile_game, package = build_commands(root, engine, target, sdk, not changed)
    run_step(configure, root, sdk_environ, runner)
    run_step(compile_game, root, sdk_environ, runner)
    run_step(package, root, environ, runner)
    try:
        count = site_upload.build_tar(out.dist, out.partial)
        os.replace(out.partial, out.tar)
    finally:
        out.partial.unlink(missing_ok=True)
    print(f"package: {count} files, {out.tar.stat().st_size} bytes, sha256 {site_upload.file_sha256(out.tar)}", flush=True)
    print(f"tar: {out.tar}", flush=True)


def build_version(root: Path) -> str:
    count = alltests_results.git(root, "rev-list", "--count", "HEAD")
    return f"{count}-{alltests_results.git(root, 'rev-parse', '--short=7', 'HEAD')}"


def one_line(error: Exception) -> str:
    return " ".join(str(error).split())


def run(argv: Sequence[str] | None = None, runner: Callable[..., subprocess.CompletedProcess] = subprocess.run,
        background: Callable[..., str] = publish_gate.start_background_tests, environ: Mapping[str, str] = os.environ) -> int:
    parser = argparse.ArgumentParser(description="Build a web target of web/targets.json and leave its package as one tar.")
    parser.add_argument("--target", required=True, help="a target of <root>/web/targets.json")
    parser.add_argument("--dry-run", action="store_true", help="print the plan; nothing is run or written and no secret is read")
    parser.add_argument("--root", type=Path, default=Path.cwd(), help="the project to build (default the current folder)")
    args = parser.parse_args(argv)
    if not deploy_targets.NAME_PATTERN.fullmatch(args.target):
        parser.error(f"{args.target!r} is not a target name")
    root = args.root.resolve()
    if not root.is_dir():
        parser.error(f"--root {root} is not a folder")

    try:
        target = deploy_targets.find(root, args.target)
        engine = build_and_deploy.engine_of(root)
        if not (engine / "tools" / "web" / build_and_deploy.PACKAGE_SCRIPT).is_file():
            raise WebTargetError(f"{root} is neither the engine nor a project that carries it as engine/")
        print(target.line, flush=True)
        version = build_version(root)
        build(root, engine, target, runner, environ, args.dry_run)
        if args.dry_run:
            print(f"dry run: the version would be {version}; nothing was run or written", flush=True)
            return EXIT_OK
    except (WebTargetError, deploy_targets.TargetsError, site_upload.UploadError, alltests_results.GitError, OSError) as error:
        print(f"error: {one_line(error)}", file=sys.stderr, flush=True)
        return EXIT_FAIL
    try:
        print(background(root, target.area, environ), flush=True)
    except (publish_gate.PublishError, alltests_results.GitError, OSError) as error:
        # The tar is made and the run is only a head start: Publish runs the tests of a commit that has no result
        print(f"alltests: not started: {one_line(error)}", flush=True)
    print(f"BUILD_VERSION={version}", flush=True)
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(run())
