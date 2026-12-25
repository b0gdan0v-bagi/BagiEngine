#!/usr/bin/env python3
"""Publishes a macOS app, a zip that `export.py build --app` made and signed, to an app page of the engine's site for
the accounts the owner approved there. The CI runs it as the job `publish` of the pipelines `macos` and `editor` of `pipelines.toml`.

    python3 <engine>/tools/export/app_target.py --publish demo-macos|editor-macos [--file ZIP]  # no --file: the file of TODO_PUBLISH_FILE

Nothing is built or signed here: the build job made the zip, so the people who try it get the bytes that were tried. The gate is the
one of the APK (`tools/alltests/publish_gate.py`): no `todo/` branch (`TODO_BUILD_BRANCH`), the worktree at the commit the zip was
built at (`TODO_BUILD_SHA`) and a green full test run of that commit, which is run (or waited for) when the commit has no result. The
zip must be the bundle of an app, one `<Name>.app` folder with `Contents/Info.plist` and an executable in `Contents/MacOS/`, so a
Windows folder or a web package never goes to an app page. The upload is `site_upload.MACOS_APP` with the access `approved`; the
token is `ENGINE_SITE_UPLOAD_TOKEN` of the environment or of the `.env` of the repository's main checkout. The last line is
`published: https://<site>/<page>/ (<versionName of the site's answer, else the short commit>)`.

Exit codes: 0 ok, 1 a refusal (one `error:` line, no token in it), 2 a bad argument.
"""

from __future__ import annotations

import argparse
import os
import sys
import zipfile
from pathlib import Path
from typing import Callable, Mapping, Sequence

TOOLS_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS_DIR / "web"))
sys.path.insert(0, str(TOOLS_DIR / "alltests"))

import alltests_results  # noqa: E402
import site_upload  # noqa: E402
from publish_gate import (PUBLISH_FILE_VARIABLE, PublishError, owner_checkout, recorded_result,  # noqa: E402
                          require_publishable, start_alltests)

DEFAULT_SITE = "engine.bagiz.dev"
EXIT_OK, EXIT_REFUSED, EXIT_USAGE = 0, 1, 2
BUNDLE_SUFFIX = ".app"
INFO_PLIST = "Contents/Info.plist"
EXECUTABLE_FOLDER = "Contents/MacOS/"


def check_app_zip(app_zip: Path) -> None:
    """Refuses a file that is not the zip of one app bundle (what `ditto -c -k --keepParent` makes of `<Name>.app`)."""
    if not zipfile.is_zipfile(app_zip):
        raise PublishError(f"not published: {app_zip} is not a zip")
    with zipfile.ZipFile(app_zip) as archive:
        names = [name for name in archive.namelist() if not name.startswith("__MACOSX/")]
    roots = {name.split("/", 1)[0] for name in names}
    if len(roots) != 1 or not next(iter(roots)).endswith(BUNDLE_SUFFIX):
        raise PublishError(f"not published: {app_zip} is not the zip of one <Name>{BUNDLE_SUFFIX} folder")
    bundle = next(iter(roots))
    inside = {name[len(bundle) + 1:] for name in names if name.startswith(f"{bundle}/")}
    if INFO_PLIST not in inside:
        raise PublishError(f"not published: {app_zip} has no {bundle}/{INFO_PLIST}")
    if not any(name.startswith(EXECUTABLE_FOLDER) and not name.endswith("/") for name in inside):
        raise PublishError(f"not published: {app_zip} has no executable under {bundle}/{EXECUTABLE_FOLDER}")


def publish_file(root: Path, app_zip: Path, site: str, page: str, env_dir: Path, area: str, environ: Mapping[str, str] = os.environ,
                 gate=alltests_results.check, tests: Callable[[Path, str, str], str] = start_alltests,
                 recorded: Callable[[Path, str], dict | None] = recorded_result, upload=site_upload.upload) -> str:
    """Publishes a zip that is already built and signed, after the gate (which runs a missing test run); the URL line."""
    if not app_zip.is_file():
        raise PublishError(f"not published: the app zip {app_zip} does not exist")
    check_app_zip(app_zip)
    require_publishable(root, area, environ, gate, tests, recorded)
    token = site_upload.read_token(env_dir, environ)
    # Every app page is for the approved accounts: the site refuses an open one
    answer = upload(site, page, app_zip, site_upload.file_sha256(app_zip), token, kind=site_upload.MACOS_APP, access="approved")
    name = answer.get("versionName") or alltests_results.git(root, "rev-parse", "--short=7", "HEAD")
    return f"published: https://{site}/{page}/ ({name})"


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--publish", required=True, metavar="PAGE", help="the app page of the site to upload to")
    parser.add_argument("--file", metavar="ZIP", help=f"the ready app zip (default ${PUBLISH_FILE_VARIABLE})")
    parser.add_argument("--area", default="engine", help="the todo area of the test run this starts when the commit has no result")
    parser.add_argument("--site", default=DEFAULT_SITE)
    parser.add_argument("--env-dir", type=Path, help="the folder of the .env with the upload token (default the repository's main checkout)")
    parser.add_argument("--root", type=Path, default=Path.cwd(), help="the repository the zip was built from (default the current folder)")
    args = parser.parse_args(argv)
    app_zip = args.file or os.environ.get(PUBLISH_FILE_VARIABLE, "")
    if not app_zip:
        parser.error(f"--file names no zip and {PUBLISH_FILE_VARIABLE} is not set")

    root = args.root.resolve()
    try:
        env_dir = (args.env_dir or owner_checkout(root)).resolve()
        print(publish_file(root, Path(app_zip).expanduser().resolve(), args.site, args.publish, env_dir, args.area), flush=True)
    except (PublishError, site_upload.UploadError, alltests_results.GitError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_REFUSED
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
