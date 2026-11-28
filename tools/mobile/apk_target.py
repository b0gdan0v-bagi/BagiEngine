#!/usr/bin/env python3
"""The APK of a build target of BagiTodo's page Builds: build the Android Release of a game, sign it with the game's own key, and with
--publish put it on a page of the engine's site for the accounts the owner approved there.

    python3 <engine>/tools/mobile/apk_target.py --target BagiDemo                         # private: the APK stays with BagiTodo
    python3 <engine>/tools/mobile/apk_target.py --target BagiDemo --publish demo-android  # gated by alltests, then uploaded

Run in the root of the game's repository (the engine's for BagiDemo): BagiTodo runs a target in a clean worktree of its own
(`git clean -ffdx` each time), so the key and the secrets are read from outside it, from the `.env` of the owner's checkout (the main
worktree of the same repository, found through git) or the environment (`--env-dir` names another folder):

    BAGI_APK_KEYSTORE          the keystore file (relative to that checkout, or absolute, `~` allowed); one key per game
    BAGI_APK_KEY_ALIAS         the key's alias in it
    BAGI_APK_STORE_PASSWORD    the keystore's password
    BAGI_APK_KEY_PASSWORD      the key's password (default: the keystore's)
    ENGINE_SITE_UPLOAD_TOKEN   with --publish: the site's upload token (`tools/web/site_upload.py`)

Nothing of them reaches the log or git: the passwords go to apksigner through its `env:` form, the token into one header.

The version code is the number of commits of HEAD (`git rev-list --count`): it grows with every commit of the base branch with no store
or network to ask, and Android installs an update only over a lower one. The APK is `build/android-release/apk/<Target>.apk` (the
Artifact of the build target); the last line `BUILD_VERSION=<code>` is the version BagiTodo shows.

--publish refuses a `todo/` branch and a commit without a green full test run (tools/alltests, the gate of the web deploy) before it
builds anything. Exit codes: 0 ok, 1 a failure (one line names it), 2 a bad argument, 77 no SDK, NDK, JDK or tool.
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
import site_upload  # noqa: E402

PRESET = "android-release"
DEFAULT_SITE = "engine.bagiz.dev"
KEYSTORE = "BAGI_APK_KEYSTORE"
KEY_ALIAS = "BAGI_APK_KEY_ALIAS"
STORE_PASSWORD = "BAGI_APK_STORE_PASSWORD"
KEY_PASSWORD = "BAGI_APK_KEY_PASSWORD"
TARGET_PATTERN = re.compile(r"[A-Za-z][A-Za-z0-9_]*")
# A versionCode is a positive int below 2100000000 (Android's limit); a commit count never comes near it
MAX_VERSION_CODE = 2_100_000_000
PRIVATE_BRANCH_PREFIX = "todo/"


class TargetError(Exception):
    """The target cannot be built or published; the message names what and never a secret."""


@dataclass(frozen=True)
class Secrets:
    keystore: Path
    alias: str
    store_password: str
    key_password: str


def owner_checkout(root: Path) -> Path:
    """The main worktree of the repository of `root`, where its `.env` lives: the folder that holds the common `.git`."""
    common = Path(alltests_results.git(root, "rev-parse", "--path-format=absolute", "--git-common-dir"))
    if common.name != ".git":
        raise TargetError(f"{root}: the repository keeps its git data in {common}, so its checkout and .env are unknown; pass --env-dir")
    return common.parent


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
    """The key of the game from the environment or `<env_dir>/.env`; a missing one is named with where it was looked for."""
    where = f"the environment or {env_dir / site_upload.ENV_FILE}"
    values = {name: _value(name, env_dir, environ) for name in (KEYSTORE, KEY_ALIAS, STORE_PASSWORD, KEY_PASSWORD)}
    missing = [name for name in (KEYSTORE, KEY_ALIAS, STORE_PASSWORD) if not values[name]]
    if missing:
        raise TargetError(f"no {', '.join(missing)} in {where}: each game signs with its own key (tools/mobile/CLAUDE.md, 'Build targets')")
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


def current_branch(root: Path, environ: Mapping[str, str] = os.environ) -> str:
    """The branch BagiTodo built (`TODO_BUILD_BRANCH`; its worktree is detached), else the checked-out one."""
    return environ.get("TODO_BUILD_BRANCH") or alltests_results.git(root, "rev-parse", "--abbrev-ref", "HEAD")


def check_publish(root: Path, environ: Mapping[str, str] = os.environ, gate=alltests_results.check) -> str:
    """Why publishing is refused, or "" when it may go on: never a `todo/` branch, and only a commit with a green full test run."""
    branch = current_branch(root, environ)
    if branch.startswith(PRIVATE_BRANCH_PREFIX):
        return f"{branch} is the branch of an entry under review: publish from the base branch, or build the private target"
    verdict = gate(root, ignored=[root / "build", *(root / folder for folder in alltests.VENV_FOLDERS)])
    return "" if verdict.green else verdict.message


def run_cmake(root: Path, target: str, runner: Callable[..., subprocess.CompletedProcess] = subprocess.run) -> None:
    for command in (["cmake", "--preset", PRESET], ["cmake", "--build", "--preset", PRESET, "--target", target]):
        print("$ " + " ".join(command), flush=True)
        if runner(command, cwd=root, check=False).returncode != 0:
            raise TargetError(f"{' '.join(command)} failed (the lines above)")


def build_signed_apk(root: Path, target: str, secrets: Secrets, *, package: str | None, label: str | None, orientation: str,
                     code: int, name: str, sdk: str | None) -> Path:
    tools = android_apk.find_tools(sdk)
    game = android_apk.read_build(root / "build" / PRESET / "android" / f"{target}.json")
    out = root / "build" / PRESET / "apk" / f"{target}.apk"
    options = android_apk.ApkOptions(out=out, package=package or android_apk.default_package(target), label=label or game.target,
                                     version_code=code, version_name=name, orientation=orientation, strip=True)
    signing = android_apk.Signing(secrets.keystore, secrets.alias, secrets.store_password, secrets.key_password)
    android_apk.build_apk(game, options, tools, signing)
    if out.stat().st_size > android_apk.MAX_APK_BYTES:
        raise TargetError(f"{out} is {out.stat().st_size} bytes, more than the {android_apk.MAX_APK_BYTES} the todo store takes")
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
    parser.add_argument("--target", required=True, help="the game's CMake target (BagiDemo, BagiMahjong)")
    parser.add_argument("--publish", metavar="PAGE", help="also upload the APK to this app page of the site (alltests-gated)")
    parser.add_argument("--site", default=DEFAULT_SITE)
    parser.add_argument("--package", help="the Android package name (default dev.bagi.<game>)")
    parser.add_argument("--label", help="the name under the icon (default the target)")
    parser.add_argument("--orientation", default="landscape", choices=sorted(android_apk.ORIENTATIONS))
    parser.add_argument("--env-dir", type=Path, help="the folder of the .env with the key (default the repository's main checkout)")
    parser.add_argument("--root", type=Path, default=Path.cwd(), help="the repository to build (default the current folder)")
    parser.add_argument("--sdk")
    args = parser.parse_args(argv)
    if not TARGET_PATTERN.fullmatch(args.target):
        parser.error(f"{args.target!r} is not a CMake target name")

    root = args.root.resolve()
    try:
        env_dir = (args.env_dir or owner_checkout(root)).resolve()
        if args.publish:
            refused = check_publish(root)
            if refused:
                raise TargetError(f"not published: {refused}")
        secrets = read_secrets(env_dir)
        code = version_code(root)
        short = alltests_results.git(root, "rev-parse", "--short=7", "HEAD")
        # A clean worktree of BagiTodo has no venv, and the Python cmake falls back to lacks the reflection generator's packages
        alltests.link_venvs(owner_checkout(root), root)
        run_cmake(root, args.target)
        apk = build_signed_apk(root, args.target, secrets, package=args.package, label=args.label, orientation=args.orientation,
                               code=code, name=f"{code}-{short}", sdk=args.sdk)
        if args.publish:
            answer = publish(apk, args.site, args.publish, env_dir)
            print(f"published: https://{args.site}/{args.publish}/ ({answer.get('versionName', code)})")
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
