#!/usr/bin/env python3
"""The commands of a web target: build a target of `web/targets.json` for the browser in this folder and leave the package as one tar;
later publish exactly that tar. The CI runs them as the jobs `web`, `preview`, `publish-workplace` and `publish-web` of pipeline `demo`
of `pipelines.toml` (the publish jobs have `TODO_PUBLISH_FILE`, `TODO_BUILD_BRANCH` and `TODO_BUILD_SHA` in their `env`); a hand run is
the same commands.

    python3 <engine>/tools/web/web_target.py --target mahjong-web              # build/web-target/mahjong-web.tar
    python3 <engine>/tools/web/web_target.py --target mahjong-web --dry-run    # print the plan; nothing is run or written
    python3 <engine>/tools/web/web_target.py --target mahjong-web --smoke      # the page also passes the browser smoke before the tar
    python3 <engine>/tools/web/web_target.py --target mahjong-web --publish-file build/web-target/mahjong-web.tar
    python3 <engine>/tools/web/web_target.py --target mahjong-web --publish-file --dry-run    # no tar needed; nothing is sent
    python3 <engine>/tools/web/web_target.py --target engine-demo --publish-file --skip-unreleased    # no release tag: exit 0, nothing sent

Run in the root of the project (the engine, or an app that carries it); `--root` names another folder. It takes that folder as it is:
no fetch and no checkout of its own (`build_and_deploy.py --target` is the one that fetches and deploys). `--publish-file` without a
path takes `TODO_PUBLISH_FILE`, builds nothing and sends the tar to the target's site page or Railway service. A target with `release`
takes only a commit with a release tag: it refuses another, or with `--skip-unreleased` skips it. `DEPLOY.md` says which
Emscripten SDK a build takes and what a publish checks.

Exit codes: 0 ok, 1 a failure (one `error:` line), 2 a bad argument. The last line of a build is
`BUILD_VERSION=<commit count>-<short sha>`, of a publish `published: <url>`. Nothing prints a token. Standard library only,
Python 3.10+.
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
sys.path.insert(0, str(TOOLS_DIR.parent / "common"))
sys.path.insert(0, str(TOOLS_DIR.parents[1] / "CI" / "scripts"))

import alltests  # noqa: E402
import alltests_results  # noqa: E402
from bagi_files import replace  # noqa: E402
import build_and_deploy  # noqa: E402
import deploy_targets  # noqa: E402
import publish_gate  # noqa: E402
import setup_emsdk  # noqa: E402
import setup_web_venv  # noqa: E402
import shader_cook  # noqa: E402
import site_upload  # noqa: E402

# Inside build/, which every project ignores and the gate of a publish leaves out of the tree's state
OUTPUT_FOLDER = Path("build") / "web-target"
DIST_SUFFIX = "-dist"
TAR_SUFFIX = ".tar"
PARTIAL_SUFFIX = ".partial"
# The target a caller may name in the environment: a publish of another target is refused. No job of pipelines.toml sets it
BUILD_TARGET_VARIABLE = "TODO_BUILD_TARGET"
RAILWAY = "railway"
RAILWAY_CHECK_TIMEOUT_SECONDS = 60
# A part of the time a publish has, of which the test run of the gate may take most
RAILWAY_UP_TIMEOUT_SECONDS = 900
SDK_PYTHONS = "python/*/bin/python3"
SMOKE_SCRIPT = Path("tools") / "web" / "tests" / "web_smoke.py"
SETUP_WEB_VENV_SCRIPT = Path("CI") / "scripts" / "setup_web_venv.py"
SDK_PYTHON_VARIABLE = "EMSDK_PYTHON"
EXIT_OK = 0
EXIT_FAIL = 1


class WebTargetError(Exception):
    """The target cannot be built or published; the message names what and never a secret."""


class Sdk(NamedTuple):
    folder: Path
    # The script that installs the SDK first (None: it is installed)
    setup: Path | None
    note: str


class Railway(NamedTuple):
    """How the Railway CLI is run for one publish."""
    program: str
    # The environment of its processes: the only place a token of the .env file goes
    environ: dict[str, str]
    flags: list[str]


class Outputs(NamedTuple):
    dist: Path
    tar: Path
    # The tar while it is written, so a file under the tar's name is always a whole one
    partial: Path


def outputs(root: Path, name: str) -> Outputs:
    folder = root / OUTPUT_FOLDER
    tar = folder / f"{name}{TAR_SUFFIX}"
    return Outputs(folder / f"{name}{DIST_SUFFIX}", tar, tar.with_name(tar.name + PARTIAL_SUFFIX))


def choose_sdk(engine: Path, folder: Path) -> Sdk:
    """The SDK of the machine in `folder`, the one of the version this engine pins; when it is not installed, `engine`'s
    setup_emsdk.py installs it there first. Every checkout and worker folder shares it, so only the machine's first build pays."""
    version = setup_emsdk.EMSDK_VERSION
    if setup_emsdk.is_installed(folder, version):
        return Sdk(folder, None, f"Emscripten SDK {version}: {folder}")
    setup = engine / build_and_deploy.SETUP_EMSDK_SCRIPT
    return Sdk(folder, setup, f"Emscripten SDK {version}: not installed in {folder}, so {setup.name} installs it there (about 2 GB, once per machine)")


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
    return alltests_results.uncommitted(root, publish_gate.ignored_folders(root))


def build_commands(root: Path, engine: Path, target: deploy_targets.Target, commits: bool, cook: list[list[str]],
                   shader_dir: Path) -> list[list[str]]:
    """The commands that cook the shaders (`cook`, none for a folder that is cooked already), then configure, build, package."""
    configure = ["cmake", "--preset", target.preset, f"{shader_cook.WEB_SHADER_DIR_DEFINITION}{shader_dir}"]
    package = build_and_deploy.package_command(root, target.preset, target.app, root / build_and_deploy.output_folder(target.preset),
                                               outputs(root, target.name).dist, engine / "tools" / "web", commits=commits)
    return [*cook, configure, ["cmake", "--build", "--preset", target.preset, "--target", target.app], package]


class SmokeVenv(NamedTuple):
    python: Path
    # The script that installs the venv first (None: it is installed)
    setup: Path | None


def smoke_venv(engine: Path, folder: Path) -> SmokeVenv:
    """The machine's Playwright venv in `folder` (CI/scripts/setup_web_venv.py), the one of the version this engine pins; when it is
    not installed, `engine`'s setup_web_venv.py installs it there first. A job's worktree is cleaned, so no venv of a checkout would
    survive it."""
    installed = setup_web_venv.is_installed(folder, setup_web_venv.PLAYWRIGHT_VERSION)
    return SmokeVenv(setup_web_venv.venv_python(folder), None if installed else engine / SETUP_WEB_VENV_SCRIPT)


def smoke_command(python: Path, engine: Path, target: deploy_targets.Target, dist: Path) -> list[str]:
    """The browser smoke of the packaged page with the target's options. Exit 77 (Playwright or the browser missing) fails the step
    like a failure: a build that asked for the smoke is not passed without one."""
    command = [str(python), str(engine / SMOKE_SCRIPT), "--dist", str(dist)]
    for pattern in target.smoke.expect:
        command += ["--expect-console", pattern]
    for pattern in target.smoke.allow:
        command += ["--allow-console", pattern]
    if not target.smoke.click:
        command.append("--no-click-check")
    if target.smoke.edits:
        command.append("--edits")
    return command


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
          environ: Mapping[str, str], dry_run: bool, smoke: bool = False, shader_dir: Path | None = None) -> None:
    """The package of `target` built from `root` and written as one tar; with `smoke`, only after the page passed the browser smoke.
    The shaders come first: a desktop build cooks them, unless `shader_dir` names a cook. A failed step leaves no tar, an earlier one
    included. A dry run prints the same decisions and commands."""
    # Before anything is removed: a machine that cannot cook the shaders and was given no folder stops here
    cook, shader_dir = shader_cook.plan(root, target.app, shader_dir)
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
    sdk = choose_sdk(engine, setup_emsdk.sdk_dir())
    print(sdk.note, flush=True)
    venv = smoke_venv(engine, setup_web_venv.venv_dir()) if smoke else None
    check = smoke_command(venv.python, engine, target, out.dist) if venv else None
    # Before the build: a venv that cannot be installed stops the run at once, not after minutes of compiling
    venv_setup = [sys.executable, str(venv.setup)] if venv and venv.setup else None
    if main != root:
        if dry_run:
            print(f"dry run: the venvs of {main} would be linked into {root} where it has none", flush=True)
        else:
            alltests.link_venvs(main, root)
    setup = [sys.executable, str(sdk.setup)] if sdk.setup else None
    if dry_run:
        for command in (venv_setup, setup):
            if command:
                print(f"+ ({root}) {build_and_deploy.format_command(command)}", flush=True)
        sdk_environment(sdk, environ)
        for command in [*build_commands(root, engine, target, not changed, cook, shader_dir), *([check] if check else [])]:
            print(f"+ ({root}) {build_and_deploy.format_command(command)}", flush=True)
        print(f"dry run: the files of {out.dist} would be written as {out.tar}", flush=True)
        return
    if venv_setup:
        run_step(venv_setup, root, environ, runner)
    if setup:
        run_step(setup, root, environ, runner)
    # After the setup: the SDK has its Python only once it is installed
    sdk_environ = sdk_environment(sdk, environ)
    *cook_steps, configure, compile_app, package = build_commands(root, engine, target, not changed, cook, shader_dir)
    # A desktop build: the Emscripten environment of the page's own steps does not belong to it
    for command in cook_steps:
        run_step(command, root, environ, runner)
    run_step(configure, root, sdk_environ, runner)
    run_step(compile_app, root, sdk_environ, runner)
    run_step(package, root, environ, runner)
    if check:
        run_step(check, root, environ, runner)
    try:
        count = site_upload.build_tar(out.dist, out.partial)
        replace(out.partial, out.tar)
    finally:
        out.partial.unlink(missing_ok=True)
    print(f"package: {count} files, {out.tar.stat().st_size} bytes, sha256 {site_upload.file_sha256(out.tar)}", flush=True)
    print(f"tar: {out.tar}", flush=True)


def build_version(root: Path) -> str:
    count = alltests_results.git(root, "rev-list", "--count", "HEAD")
    return f"{count}-{alltests_results.git(root, 'rev-parse', '--short=7', 'HEAD')}"


def publish_url(target: deploy_targets.Target) -> str:
    return f"https://{target.site}/{target.page}/" if target.kind == deploy_targets.KIND_SITE else f"https://{target.address}/"


def is_preview(target: deploy_targets.Target) -> bool:
    """A page of a site that only the owner can open: the CI's gate sends a build there to be tried while the tests run, so its
    publish skips the test gate and keeps every other refusal. The site holds the rule, and the upload names it (a 422 otherwise)."""
    return target.kind == deploy_targets.KIND_SITE and target.access == deploy_targets.ACCESS_OWNER


def check_request(target: deploy_targets.Target, root: Path, tar: Path | None, environ: Mapping[str, str]) -> None:
    """The refusals of a publish that need no more than the arguments, the environment and the branch."""
    if tar is None:
        raise WebTargetError(f"--publish-file names no tar and {publish_gate.PUBLISH_FILE_VARIABLE} is not set")
    if not tar.is_file():
        raise WebTargetError(f"{tar} is not a file: nothing to publish")
    asked = environ.get(BUILD_TARGET_VARIABLE)
    if asked and asked != target.name:
        raise WebTargetError(f"{BUILD_TARGET_VARIABLE} is {asked!r}, the command publishes {target.name!r}")
    refused = publish_gate.branch_refusal(publish_gate.current_branch(root, environ))
    if refused:
        raise WebTargetError(f"not published: {refused}")
    if target.release:
        head = alltests_results.git(root, "rev-parse", "HEAD")
        if not publish_gate.release_tag(root, head):
            raise WebTargetError(f"not published: commit {head[:12]} has no release tag v<X.Y.Z>, and {target.name} takes releases only")


def check_package(root: Path, target: deploy_targets.Target, tar: Path) -> dict:
    """The manifest of the package in `tar`, which has to be the target's app built from the commits `root` is at: a tar of another
    commit, or of a tree with uncommitted changes, does not go out under the green result of this one."""
    manifest = site_upload.tar_manifest(tar)
    if manifest.get("game") != target.app:
        raise WebTargetError(f"{tar} is not a package of {target.app}: its manifest names another app")
    expected = build_and_deploy.head_commits(root)
    if "game" not in expected:
        raise WebTargetError(f"git names no commit of {root}, so the package cannot be compared with it")
    recorded = manifest.get("commits")
    if recorded != expected:
        said = "records no commits (a build of a tree with uncommitted changes)" if not recorded else "records other commits"
        wanted = ", ".join(f"{name} {commit[:12]}" for name, commit in expected.items())
        raise WebTargetError(f"{tar} {said}, {root} is at {wanted}: build the target again")
    return manifest


def railway_token(env_dir: Path, environ: Mapping[str, str]) -> tuple[str | None, str]:
    """`RAILWAY_TOKEN` and where it was found: the environment first, else `<env_dir>/.env`; (None, "") when neither holds one."""
    variable = build_and_deploy.RAILWAY_TOKEN_VARIABLE
    value, where = environ.get(variable), "the environment"
    env_file = env_dir / site_upload.ENV_FILE
    if not value and env_file.is_file():
        value, where = site_upload.env_value(env_file, variable), str(env_file)
    if not value:
        return None, ""
    if not site_upload.TOKEN_PATTERN.fullmatch(value):
        raise WebTargetError(f"{variable} in {where} is not usable: it must be printable ASCII with no space or control character")
    return value, where


def railway_answers(railway: Railway, verb: str, folder: Path, runner: Callable[..., subprocess.CompletedProcess]) -> bool:
    """Whether `railway <verb>` succeeds in `folder`. Its output is captured and dropped: it names the owner's account and projects,
    and the log of a publish is kept in the store."""
    try:
        completed = runner([railway.program, verb], cwd=folder, env=railway.environ, check=False, capture_output=True,
                           stdin=subprocess.DEVNULL, timeout=RAILWAY_CHECK_TIMEOUT_SECONDS)
    except (OSError, subprocess.SubprocessError) as error:
        raise WebTargetError(f"`railway {verb}` did not run to its end ({type(error).__name__})") from None
    return completed.returncode == 0


def railway_access(root: Path, target: deploy_targets.Target, env_dir: Path, environ: Mapping[str, str],
                   which: Callable[[str], str | None], runner: Callable[..., subprocess.CompletedProcess]) -> Railway:
    """The Railway CLI with a credential and a project for `target`: a project token, else the login of this machine with the
    project of the target or the one linked to the publish folder. Says which, never a value."""
    variable = build_and_deploy.RAILWAY_TOKEN_VARIABLE
    program = which(RAILWAY)
    if not program:
        raise WebTargetError("the Railway CLI (`railway`) is not on PATH: https://docs.railway.com/guides/cli")
    token, where = railway_token(env_dir, environ)
    # An empty variable of the environment is dropped, so the CLI does not take it for a token
    environment = {name: value for name, value in environ.items() if name != variable}
    if token:
        environment[variable] = token
    railway = Railway(program, environment, build_and_deploy.railway_flags(target, environment))
    if token:
        print(f"railway: {variable} of {where}, which carries its project and environment", flush=True)
        return railway
    if not railway_answers(railway, "whoami", root, runner):
        raise WebTargetError(f"the Railway CLI is not logged in: run `railway login` on this machine, or set {variable} in the "
                             f"environment or in {env_dir / site_upload.ENV_FILE}")
    if target.project:
        place = f"project {target.project}, environment {target.environment} of the target"
    elif railway_answers(railway, "status", build_and_deploy.railway_folder(root / build_and_deploy.STAGE_FOLDER), runner):
        place = f"the project linked to {root}"
    else:
        raise WebTargetError(f"no Railway project for {target.name}: give the target 'project' and 'environment' in "
                             f"{deploy_targets.TARGETS_FILE.as_posix()}, set {variable}, or run `railway link` in {root}")
    print(f"railway: the login of this machine, {place}", flush=True)
    return railway


def upload_page(target: deploy_targets.Target, tar: Path, sha256: str, token: str, upload: Callable[..., dict]) -> None:
    print(f"package: {tar.stat().st_size} bytes, sha256 {sha256}", flush=True)
    print(f"POST https://{target.site}{site_upload.BUILDS_PATH}{target.page}/drive via Drive, access {target.access}", flush=True)
    build_and_deploy.report_answer(upload(target.site, target.page, tar, sha256, token, access=target.access))


def railway_up_command(program: str, stage_dir: Path, target: deploy_targets.Target, flags: list[str]) -> list[str]:
    # --no-gitignore: the staging holds exactly what has to go up, whatever the project ignores
    return [program, "up", str(stage_dir), "--path-as-root", "--no-gitignore", "--service", target.service, "--detach", *flags]


def deploy_service(root: Path, engine: Path, target: deploy_targets.Target, tar: Path, manifest: dict, railway: Railway,
                   which: Callable[[str], str | None], runner: Callable[..., subprocess.CompletedProcess]) -> None:
    """The files of `tar` and the server of this folder, staged and handed to `railway up`. An editor page passes the access check of
    the service before anything is staged."""
    stage_dir = root / build_and_deploy.STAGE_FOLDER
    if build_and_deploy.is_editor_preset(target.preset) or manifest.get("editor"):
        door = build_and_deploy.editor_access(target.service, stage_dir, which, runner, railway.flags, railway.environ)
        print(f"editor page: the service {target.service} is behind {door}", flush=True)
    build_and_deploy.stage_server(stage_dir, root, engine / "tools" / "web")
    count = site_upload.extract_tar(tar, stage_dir / "dist")
    print(f"staged: {count} files of {tar} and {', '.join(build_and_deploy.STAGED_FILES)} in {stage_dir}", flush=True)
    command = railway_up_command(railway.program, stage_dir, target, railway.flags)
    print(f"+ ({stage_dir}) {build_and_deploy.format_command(command)}", flush=True)
    try:
        completed = runner(command, cwd=stage_dir, env=railway.environ, check=False, stdin=subprocess.DEVNULL,
                           timeout=RAILWAY_UP_TIMEOUT_SECONDS)
    except subprocess.TimeoutExpired:
        raise WebTargetError(f"`railway up` did not end within {RAILWAY_UP_TIMEOUT_SECONDS} s: the dashboard of the service "
                             "says whether the upload arrived") from None
    except OSError as error:
        raise WebTargetError(f"cannot start `railway up`: {error}") from None
    if completed.returncode != 0:
        raise WebTargetError(f"`railway up` failed with exit code {completed.returncode} (the lines above)")
    print(f"Railway accepted the upload; {target.address} serves it once the deployment is up, which is not checked here", flush=True)


def publish(root: Path, engine: Path, target: deploy_targets.Target, tar: Path | None, environ: Mapping[str, str],
            runner: Callable[..., subprocess.CompletedProcess], which: Callable[[str], str | None], upload: Callable[..., dict],
            gate, tests: Callable[[Path, str, str], str], recorded: Callable[[Path, str], dict | None],
            skip_unreleased: bool = False) -> None:
    """Sends exactly `tar` to the destination of `target`. Every refusal that can be known comes before the gate, which may run the
    full test run, and nothing leaves the machine before the gate has passed. An owner's preview page has no test gate. With
    `skip_unreleased`, a commit that a release target would refuse for its missing tag is left alone instead: nothing is asked for."""
    if skip_unreleased and target.release:
        # First: a folder at another commit than the build's must fail, not pass as a skip
        head = publish_gate.require_build_commit(root, environ)
        if not publish_gate.release_tag(root, head):
            print(f"skipped: commit {head[:12]} has no release tag v<X.Y.Z>, so nothing goes to {publish_url(target)}", flush=True)
            return
    check_request(target, root, tar, environ)
    sha256 = site_upload.file_sha256(tar)
    manifest = check_package(root, target, tar)
    env_dir = site_upload.main_checkout(root)
    token = railway = None
    if target.kind == deploy_targets.KIND_SITE:
        token = site_upload.read_token(env_dir, environ)
        site_upload.find_bagi_ci(which)
    else:
        railway = railway_access(root, target, env_dir, environ, which, runner)
    if is_preview(target):
        publish_gate.require_build_commit(root, environ)
        print(f"test gate: not asked, page {target.page} is the owner's preview, tried before the tests end", flush=True)
    else:
        publish_gate.require_publishable(root, target.area, environ, gate, tests, recorded)
    if site_upload.file_sha256(tar) != sha256:
        raise WebTargetError(f"not published: {tar} changed while it was checked")
    if railway:
        deploy_service(root, engine, target, tar, manifest, railway, which, runner)
    else:
        upload_page(target, tar, sha256, token, upload)
    print(f"published: {publish_url(target)}", flush=True)


def publish_dry_run(root: Path, target: deploy_targets.Target, tar: Path | None, environ: Mapping[str, str], gate,
                    skip_unreleased: bool = False) -> None:
    """What a publish would take, ask and run. It reads no secret, uses no network and writes nothing."""
    if tar is None:
        print(f"dry run: no tar: {publish_gate.PUBLISH_FILE_VARIABLE} is unset and --publish-file names none", flush=True)
    else:
        print(f"dry run: the tar {tar}{'' if tar.is_file() else ' (there is no such file)'}", flush=True)
    if target.release:
        head = alltests_results.git(root, "rev-parse", "HEAD")
        tag = publish_gate.release_tag(root, head)
        if not tag and skip_unreleased:
            print(f"dry run: commit {head[:12]} has no release tag v<X.Y.Z>, so the publish would be skipped; nothing was sent or written",
                  flush=True)
            return
        said = f"carries {tag}" if tag else "has no release tag v<X.Y.Z>, so a publish refuses"
        print(f"dry run: {target.name} takes releases only: commit {head[:12]} {said}", flush=True)
    if is_preview(target):
        refused = publish_gate.branch_refusal(publish_gate.current_branch(root, environ))
        said = f"refuses: {refused}" if refused else "passes"
        print(f"dry run: the test gate is not asked, page {target.page} is the owner's preview; as things stand the branch {said}",
              flush=True)
    else:
        refused = publish_gate.check_publish(root, environ, gate)
        said = f"refuses: {refused}" if refused else "passes"
        print(f"dry run: as things stand the gate {said} (a publish first runs the tests of a commit that has no result)", flush=True)
    env_file = site_upload.main_checkout(root) / site_upload.ENV_FILE
    if target.kind == deploy_targets.KIND_SITE:
        print(f"dry run: POST https://{target.site}{site_upload.BUILDS_PATH}{target.page}/drive via Drive, access {target.access}", flush=True)
        print(f"dry run: {site_upload.BAGI_CI} would be looked for on PATH and run as `{site_upload.BAGI_CI} drive put {target.page} <tar>`",
              flush=True)
        print(f"dry run: the token would be read from {site_upload.ENV_VARIABLE} of the environment or of {env_file}", flush=True)
    else:
        variable = build_and_deploy.RAILWAY_TOKEN_VARIABLE
        stage_dir = root / build_and_deploy.STAGE_FOLDER
        checked = "would be checked (`railway variable list`) before the staging"
        if not build_and_deploy.is_editor_preset(target.preset):
            checked = f"{checked} only if the manifest of the package says editor"
        print(f"dry run: the Railway service {target.service}, {target.address}", flush=True)
        print(f"dry run: {variable} would be read from the environment or from {env_file}; without it the login of this machine is "
              "used", flush=True)
        print(f"dry run: the access of the service {checked}", flush=True)
        print(f"dry run: {stage_dir} would be emptied and get the files of the tar in dist/ and "
              f"{', '.join(build_and_deploy.STAGED_FILES)}", flush=True)
        # No token is read, so the line is the one of a publish with the login
        flags = build_and_deploy.railway_flags(target, {})
        command = railway_up_command(RAILWAY, stage_dir, target, flags)
        without = f" (with {variable}: without {flags[0]} and {flags[2]})" if flags else ""
        print(f"+ ({stage_dir}) {build_and_deploy.format_command(command)}{without}", flush=True)
    print(f"dry run: it would end with `published: {publish_url(target)}`; nothing was sent or written", flush=True)


def one_line(error: Exception) -> str:
    return " ".join(str(error).split())


def run(argv: Sequence[str] | None = None, runner: Callable[..., subprocess.CompletedProcess] = subprocess.run,
        background: Callable[..., str] = publish_gate.start_background_tests, environ: Mapping[str, str] = os.environ,
        which: Callable[[str], str | None] = shutil.which, upload: Callable[..., dict] = site_upload.upload,
        gate=alltests_results.check, tests: Callable[[Path, str, str], str] = publish_gate.start_alltests,
        recorded: Callable[[Path, str], dict | None] = publish_gate.recorded_result) -> int:
    parser = argparse.ArgumentParser(description="Build a web target of web/targets.json into one tar, or publish such a tar.")
    parser.add_argument("--target", required=True, help="a target of <root>/web/targets.json")
    parser.add_argument("--publish-file", nargs="?", const="", metavar="TAR",
                        help=f"build nothing and publish this tar (without a path: {publish_gate.PUBLISH_FILE_VARIABLE})")
    parser.add_argument("--dry-run", action="store_true", help="print the plan; nothing is run, sent or written and no secret is read")
    parser.add_argument("--skip-unreleased", action="store_true",
                        help="with a target that takes releases only, exit 0 and send nothing for a commit with no release tag; a publish only")
    parser.add_argument("--no-tests", action="store_true", help="start no test run after the build (a pipeline has one as a job of its own)")
    parser.add_argument("--smoke", action="store_true",
                        help="run the browser smoke on the page before the tar is written, with the target's 'smoke' options; a build only")
    parser.add_argument("--shader-dir", type=Path, help="a folder a desktop cook wrote (<desktop build>/cooked/<app>): its shaders go into "
                        "the page and no cook is run (default: this OS's release preset cooks <app>Cook first); a build only")
    parser.add_argument("--root", type=Path, default=Path.cwd(), help="the project (default the current folder)")
    args = parser.parse_args(argv)
    if not deploy_targets.NAME_PATTERN.fullmatch(args.target):
        parser.error(f"{args.target!r} is not a target name")
    root = args.root.resolve()
    if not root.is_dir():
        parser.error(f"--root {root} is not a folder")
    if args.smoke and args.publish_file is not None:
        parser.error("--smoke belongs to a build, not to --publish-file")
    if args.shader_dir and args.publish_file is not None:
        parser.error("--shader-dir belongs to a build, not to --publish-file")
    if args.skip_unreleased and args.publish_file is None:
        parser.error("--skip-unreleased belongs to --publish-file")

    try:
        target = deploy_targets.find(root, args.target)
        engine = build_and_deploy.engine_of(root)
        if not (engine / "tools" / "web" / build_and_deploy.PACKAGE_SCRIPT).is_file():
            raise WebTargetError(f"{root} is neither the engine nor a project that carries it as engine/")
        print(target.line, flush=True)
        if args.publish_file is not None:
            named = args.publish_file or environ.get(publish_gate.PUBLISH_FILE_VARIABLE)
            tar = Path(named).resolve() if named else None
            if args.dry_run:
                publish_dry_run(root, target, tar, environ, gate, args.skip_unreleased)
            else:
                publish(root, engine, target, tar, environ, runner, which, upload, gate, tests, recorded, args.skip_unreleased)
            return EXIT_OK
        version = build_version(root)
        build(root, engine, target, runner, environ, args.dry_run, args.smoke, args.shader_dir)
        if args.dry_run:
            print(f"dry run: the version would be {version}; nothing was run or written", flush=True)
            return EXIT_OK
    except (WebTargetError, deploy_targets.TargetsError, site_upload.UploadError, alltests_results.GitError, publish_gate.PublishError,
            build_and_deploy.DeployError, shader_cook.ShaderCookError, OSError) as error:
        print(f"error: {one_line(error)}", file=sys.stderr, flush=True)
        return EXIT_FAIL
    try:
        if not args.no_tests:
            print(background(root, target.area, environ), flush=True)
    except (publish_gate.PublishError, alltests_results.GitError, OSError) as error:
        # The tar is made and the run is only a head start: the publish runs the tests of a commit that has no result
        print(f"alltests: not started: {one_line(error)}", flush=True)
    print(f"BUILD_VERSION={version}", flush=True)
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(run())
