#!/usr/bin/env python3
"""The APK of an app: build the Android Release, sign it with the app's own key, and with --publish put it on a page of the engine's
site for the accounts the owner approved there. The CI runs it as the `apk` and `publish-apk` jobs of pipeline `demo` of `pipelines.toml`.

    python3 <engine>/tools/mobile/apk_target.py --target BagiDemo                         # the APK stays in build/android-release/apk
    python3 <engine>/tools/mobile/apk_target.py --target BagiDemo --publish demo-android  # gated by alltests, then uploaded
    python3 <engine>/tools/mobile/apk_target.py --target BagiDemo --publish demo-android --publish-file  # the file of TODO_PUBLISH_FILE
    python3 <engine>/tools/mobile/apk_target.py --target BagiDemo --editor                # the APK with the editor, beside the player's

Run in the root of the app's repository (the engine's for BagiDemo): a CI job runs in a clean worktree of its own
(`git clean -ffdx` each time), so the key and the secrets are read from outside it, from the `.env` of the owner's checkout (the main
worktree of the same repository, found through git) or the environment (`--env-dir` names another folder):

    BAGI_APK_KEYSTORE          the keystore file (relative to that checkout, or absolute, `~` allowed); one key per app
    BAGI_APK_KEY_ALIAS         the key's alias in it
    BAGI_APK_STORE_PASSWORD    the keystore's password
    BAGI_APK_KEY_PASSWORD      the key's password (default: the keystore's)
    ENGINE_SITE_UPLOAD_TOKEN   with --publish: the site's upload token (`tools/web/site_upload.py`)

Nothing of them reaches the log or git: the passwords go to apksigner through its `env:` form, the token into one header.

The version code is the number of commits of HEAD (`git rev-list --count`): it grows with every commit of the base branch with no store
or network to ask, and Android installs an update only over a lower one. The phone has no shader tools, so the build first cooks the target's shaders with this OS's desktop release preset
(tools/web/shader_cook.py) and configures with -DENGINE_ANDROID_SHADER_DIR=<the cook>; --shader-dir names a cook that exists.
The APK is `build/android-release/apk/<Target>.apk` (the artifact of the `apk` job); the last line is `BUILD_VERSION=<code>`.
--editor builds the preset `android-editor` instead: `build/android-editor/apk/<Target>Editor.apk`, a package and a label of its own.

The run that gates an APK (tools/alltests) is the suite `apk` where the repository declares the test preset `<p>-apk`, else the
full run; a green full run satisfies both.
--publish refuses a `todo/` branch and a commit without a green run before it builds anything. A build without --publish whose
commit has no result starts that run in the background once the APK is ready and does not wait for it: the tests run while the
owner tries the APK, so the publish finds the result.

--publish-file [APK] publishes an APK that is already built and signed (the job `publish-apk` runs it in a clean worktree at the
build's commit, with TODO_PUBLISH_FILE, TODO_BUILD_BRANCH and TODO_BUILD_SHA in its `env`): nothing is built or signed, so the phone
that tested the file gets the same bytes. A commit with no result gets the run here: it waits for the run that holds the test
folder, or starts one, and the file goes up only when it is green; a red result, old or new, refuses. The last line is
`published: <url> (<versionName>)`.

The APK is checked for the NDK's licence texts (tools/mobile/android_notices.py) after it is built and before a ready file is gated or
uploaded; the engine's build appends them, so a pipeline needs no step of its own.

Exit codes: 0 ok, 1 a failure (one line names it), 2 a bad argument, 77 no SDK, NDK, JDK or tool.
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Mapping, Sequence

TOOLS_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS_DIR / "mobile"))
sys.path.insert(0, str(TOOLS_DIR / "web"))
sys.path.insert(0, str(TOOLS_DIR / "alltests"))

import alltests  # noqa: E402
import alltests_results  # noqa: E402
import android_apk  # noqa: E402
import android_notices  # noqa: E402
import shader_cook  # noqa: E402
import site_upload  # noqa: E402
from publish_gate import (ALLTESTS_SCRIPT, BACKGROUND_LOG, PUBLISH_FILE_VARIABLE, PublishError, check_publish,  # noqa: E402,F401
                          declared_suite, owner_checkout, recorded_result, require_publishable, start_alltests, start_background_tests)

PRESET = "android-release"
EDITOR_PRESET = "android-editor"
SHADER_DIR_DEFINITION = "-DENGINE_ANDROID_SHADER_DIR="
# The test suite that gates an APK in a repository that declares it
TEST_SUITE = "apk"
DEFAULT_SITE = "engine.bagiz.dev"
KEYSTORE = "BAGI_APK_KEYSTORE"
KEY_ALIAS = "BAGI_APK_KEY_ALIAS"
STORE_PASSWORD = "BAGI_APK_STORE_PASSWORD"
KEY_PASSWORD = "BAGI_APK_KEY_PASSWORD"
TARGET_PATTERN = re.compile(r"[A-Za-z][A-Za-z0-9_]*")
# A versionCode is a positive int below 2100000000 (Android's limit); a commit count never comes near it
MAX_VERSION_CODE = 2_100_000_000
BUILD_VERSION_VARIABLE = "TODO_BUILD_VERSION"
# One type with the publish gate's, so `main` reports a refusal of either the same way
TargetError = PublishError


@dataclass(frozen=True)
class Secrets:
    keystore: Path
    alias: str
    store_password: str
    key_password: str


def _value(name: str, env_dir: Path, environ: Mapping[str, str]) -> str | None:
    if environ.get(name):
        return environ[name]
    env_file = env_dir / site_upload.ENV_FILE
    if not env_file.is_file():
        return None
    try:
        return site_upload.env_value(env_file, name) or None
    except site_upload.UploadError as error:
        raise TargetError(str(error)) from None


def read_secrets(env_dir: Path, environ: Mapping[str, str] = os.environ) -> Secrets:
    """The key of the app from the environment or `<env_dir>/.env`; a missing one is named with where it was looked for."""
    where = f"the environment or {env_dir / site_upload.ENV_FILE}"
    values = {name: _value(name, env_dir, environ) for name in (KEYSTORE, KEY_ALIAS, STORE_PASSWORD, KEY_PASSWORD)}
    missing = [name for name in (KEYSTORE, KEY_ALIAS, STORE_PASSWORD) if not values[name]]
    if missing:
        raise TargetError(f"no {', '.join(missing)} in {where}: each app signs with its own key (tools/mobile/CLAUDE.md, 'Build targets')")
    keystore = Path(values[KEYSTORE]).expanduser()
    if not keystore.is_absolute():
        keystore = env_dir / keystore
    if not keystore.is_file():
        raise TargetError(f"the keystore {keystore} named by {KEYSTORE} does not exist")
    return Secrets(keystore, values[KEY_ALIAS], values[STORE_PASSWORD], values[KEY_PASSWORD] or values[STORE_PASSWORD])


def version_code(root: Path) -> int:
    code = int(alltests_results.git(root, "rev-list", "--count", "HEAD"))
    if not 0 < code < MAX_VERSION_CODE:
        raise TargetError(f"the commit count {code} is no Android version code")
    return code


def check_notices(apk: Path, preset: str = PRESET) -> None:
    problems = android_notices.verify(apk)
    if problems:
        raise TargetError("\n".join(problems) + "\nthe engine's build appends the NDK's licence texts to the notices file: rebuild the target "
                          "(cmake --build --preset " + preset + " --target <Target>) so its POST_BUILD step runs")


def publish_file(root: Path, apk: Path, site: str, page: str, env_dir: Path, area: str, environ: Mapping[str, str] = os.environ,
                 gate=alltests_results.check, tests: Callable[[Path, str, str], str] = start_alltests,
                 recorded: Callable[[Path, str], dict | None] = recorded_result, upload=site_upload.upload, preset: str = PRESET) -> str:
    """Publish an APK that is already built and signed, after the gate (which runs a missing test run); the URL line."""
    if not apk.is_file():
        raise TargetError(f"not published: the APK {apk} does not exist")
    if apk.stat().st_size > android_apk.MAX_APK_BYTES:
        raise TargetError(f"not published: {apk} is {apk.stat().st_size} bytes, more than {android_apk.MAX_APK_BYTES}")
    check_notices(apk, preset)
    require_publishable(root, area, environ, gate, tests, recorded, suite=declared_suite(root, TEST_SUITE))
    answer = publish(apk, site, page, env_dir, environ, upload)
    name = answer.get("versionName") or environ.get(BUILD_VERSION_VARIABLE) or version_code(root)
    return f"published: https://{site}/{page}/ ({name})"


def run_cmake(root: Path, target: str, shader_dir: Path | None = None,
              runner: Callable[..., subprocess.CompletedProcess] = subprocess.run, preset: str = PRESET) -> None:
    """The phone has no shader tool: a desktop build cooks the shaders first (`shader_dir`: a cook that exists, so none is run), and the
    configure hands their folder to the bundle (cmake/BagiAndroid.cmake)."""

    def run_step(command: list[str], folder: Path) -> int:
        print("$ " + " ".join(command), flush=True)
        return runner(command, cwd=folder, check=False).returncode

    try:
        if shader_dir is None:
            shader_dir = shader_cook.cook_shader_dir(root, target, shader_cook.host_preset(), run_step)
        else:
            shader_cook.check_cooked(shader_dir, target)
    except shader_cook.ShaderCookError as error:
        raise TargetError(str(error)) from None
    for command in (["cmake", "--preset", preset, f"{SHADER_DIR_DEFINITION}{shader_dir}"], ["cmake", "--build", "--preset", preset, "--target", target]):
        if run_step(command, root) != 0:
            raise TargetError(f"{' '.join(command)} failed (the lines above)")


def build_signed_apk(root: Path, target: str, secrets: Secrets, *, package: str | None, label: str | None, orientation: str | None,
                     code: int, name: str, sdk: str | None, preset: str = PRESET) -> Path:
    tools = android_apk.find_tools(sdk)
    app = android_apk.read_build(root / "build" / preset / "android" / f"{target}.json")
    names = android_apk.default_names(target, app.editor)
    out = root / "build" / preset / "apk" / names.file
    options = android_apk.ApkOptions(out=out, package=package or names.package, label=label or names.label,
                                     version_code=code, version_name=name, orientation=orientation or names.orientation, strip=True)
    signing = android_apk.Signing(secrets.keystore, secrets.alias, secrets.store_password, secrets.key_password)
    android_apk.build_apk(app, options, tools, signing)
    if out.stat().st_size > android_apk.MAX_APK_BYTES:
        raise TargetError(f"{out} is {out.stat().st_size} bytes, more than the {android_apk.MAX_APK_BYTES} the todo store takes")
    check_notices(out, preset)
    return out


def publish(apk: Path, site: str, page: str, env_dir: Path, environ: Mapping[str, str] = os.environ, upload=site_upload.upload) -> dict:
    token = environ.get(site_upload.ENV_VARIABLE) or _value(site_upload.ENV_VARIABLE, env_dir, {})
    if not token:
        raise TargetError(f"no {site_upload.ENV_VARIABLE} in the environment or {env_dir / site_upload.ENV_FILE}: the site's upload token")
    try:
        # Every app page is for the approved accounts (the owner's decision of 2026-11-28): the site refuses an open one
        return upload(site, page, apk, site_upload.file_sha256(apk), token, kind=site_upload.APP, access="approved")
    except site_upload.UploadError as error:
        raise TargetError(str(error)) from None


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--target", required=True, help="the app's CMake target (BagiDemo, BagiMahjong)")
    parser.add_argument("--editor", action="store_true",
                        help=f"the APK with the editor (preset {EDITOR_PRESET}): <target>Editor.apk, installed beside the player's")
    parser.add_argument("--publish", metavar="PAGE",
                        help=f"also upload the APK to this app page of the site (gated by the test suite {TEST_SUITE} where the repository declares it, else the full run)")
    parser.add_argument("--publish-file", nargs="?", const="", metavar="APK",
                        help=f"publish this ready APK (no path: ${PUBLISH_FILE_VARIABLE}) instead of building one; needs --publish")
    parser.add_argument("--shader-dir", type=Path, help=f"a folder a desktop cook wrote (<desktop build>/cooked/<target>): its shaders go into the APK and no cook is run (default: this OS's {shader_cook.COOK_CONFIG} preset cooks <target>{shader_cook.COOK_SUFFIX} first)")
    parser.add_argument("--no-tests", action="store_true", help="start no test run after the build (a pipeline has one as a job of its own)")
    parser.add_argument("--area", default="engine", help="the todo area of the test run a build or --publish-file starts (an app names its own)")
    parser.add_argument("--site", default=DEFAULT_SITE)
    parser.add_argument("--package", help="the Android package name (default dev.bagi.<app>, with .editor with --editor)")
    parser.add_argument("--label", help="the name under the icon (default the target, <target> Editor with --editor)")
    parser.add_argument("--orientation", choices=sorted(android_apk.ORIENTATIONS), help="default landscape, all with --editor")
    parser.add_argument("--env-dir", type=Path, help="the folder of the .env with the key (default the repository's main checkout)")
    parser.add_argument("--root", type=Path, default=Path.cwd(), help="the repository to build (default the current folder)")
    parser.add_argument("--sdk")
    args = parser.parse_args(argv)
    if not TARGET_PATTERN.fullmatch(args.target):
        parser.error(f"{args.target!r} is not a CMake target name")
    if args.publish_file is not None and not args.publish:
        parser.error("--publish-file needs --publish <page>")
    apk_file = args.publish_file or os.environ.get(PUBLISH_FILE_VARIABLE, "")
    if args.publish_file is not None and not apk_file:
        parser.error(f"--publish-file names no APK and {PUBLISH_FILE_VARIABLE} is not set")

    root = args.root.resolve()
    preset = EDITOR_PRESET if args.editor else PRESET
    try:
        env_dir = (args.env_dir or owner_checkout(root)).resolve()
        if args.publish_file is not None:
            print(publish_file(root, Path(apk_file).expanduser().resolve(), args.site, args.publish, env_dir, args.area, preset=preset), flush=True)
            return android_apk.EXIT_OK
        if args.publish:
            refused = check_publish(root, suite=declared_suite(root, TEST_SUITE))
            if refused:
                raise TargetError(f"not published: {refused}")
        secrets = read_secrets(env_dir)
        code = version_code(root)
        short = alltests_results.git(root, "rev-parse", "--short=7", "HEAD")
        # A clean worktree of a CI job has no venv, and the Python cmake falls back to lacks the reflection generator's packages
        alltests.link_venvs(owner_checkout(root), root)
        run_cmake(root, args.target, args.shader_dir.resolve() if args.shader_dir else None, preset=preset)
        apk = build_signed_apk(root, args.target, secrets, package=args.package, label=args.label, orientation=args.orientation,
                               code=code, name=f"{code}-{short}", sdk=args.sdk, preset=preset)
        if args.publish:
            answer = publish(apk, args.site, args.publish, env_dir)
            print(f"published: https://{args.site}/{args.publish}/ ({answer.get('versionName', code)})")
        elif not args.no_tests:
            print(start_background_tests(root, args.area, suite=declared_suite(root, TEST_SUITE)), flush=True)
    except android_apk.MissingTool as error:
        print(f"skip: {error}", file=sys.stderr)
        return android_apk.EXIT_SKIP
    except (TargetError, android_apk.ApkError, alltests_results.GitError) as error:
        print(f"error: {error}", file=sys.stderr)
        return android_apk.EXIT_FAIL
    print(f"BUILD_VERSION={code}", flush=True)
    return android_apk.EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
