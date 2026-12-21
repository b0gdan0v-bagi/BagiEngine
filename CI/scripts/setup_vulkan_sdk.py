#!/usr/bin/env python3
"""
Install the pinned LunarG Vulkan SDK on a machine that has none (a CI runner), into a folder named after its version outside every
checkout: `~/.cache/bagi-vulkan-sdk/<version>`. macOS only.

    python3 CI/scripts/setup_vulkan_sdk.py               # install when it is missing; prints the VULKAN_SDK folder
    python3 CI/scripts/setup_vulkan_sdk.py --root <dir>  # install into <dir> instead
    python3 CI/scripts/setup_vulkan_sdk.py --check       # exit 0 when it is installed, 1 when not; no network, no change
    python3 CI/scripts/setup_vulkan_sdk.py --where       # print the VULKAN_SDK folder; nothing else

Stdout holds only the VULKAN_SDK folder (`<root>/macOS`; its `bin` has `glslc`, `slangc`, `spirv-cross`), so a shell can take it
into a variable; everything else goes to stderr. Under GitHub Actions the folder is also appended to the files of `GITHUB_ENV`
(as `VULKAN_SDK`) and `GITHUB_PATH` (its `bin`), for the later steps of the job.

`SDK_VERSION` and `SDK_SHA256` move together: the hash is the one LunarG publishes at
https://sdk.lunarg.com/sdk/sha/<version>/mac/vulkansdk-macos-<version>.zip.txt, and nothing of a download with another hash is
unpacked or run. The installer gets `copy_only=1`, so it needs no `sudo` and copies nothing into `/usr/local`. A folder counts as
installed only when this script finished an install of the pinned version there; a folder with other files is refused, not
overwritten. The download goes to a temporary folder (`TMPDIR`). Standard library only. Exit code: 0 done (or installed, with
`--check`), 1 not installed (`--check`) or the install failed, 2 the machine or the folder cannot take it.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path

# Not older than the SDK the engine names for its oldest slangc (kMinSlangcVulkanSdk, BECore/Renderer/Shader/ShaderToolRun.h)
SDK_VERSION = "1.4.363.0"
SDK_SHA256 = "163431e0203c8215286a17cf393643ce6b951f77d1b4f74ab30821a1f0beb09b"
SDK_URL = "https://sdk.lunarg.com/sdk/download/{version}/mac/vulkansdk-macos-{version}.zip"

CACHE_FOLDER = "bagi-vulkan-sdk"
TOOLS = ("glslc", "slangc", "spirv-cross")
# Written after the installer succeeded: an interrupted install leaves tools behind without it
MARKER = "bagi-installed.txt"
DOWNLOAD_TIMEOUT_SECONDS = 60


class SetupError(Exception):
    """The install cannot go on; the message says what to do, `code` is the exit code."""

    def __init__(self, message: str, code: int = 2):
        super().__init__(message)
        self.code = code


def default_root(environ=os.environ) -> Path:
    home = environ.get("HOME")
    return (Path(home) if home else Path.home()) / ".cache" / CACHE_FOLDER / SDK_VERSION


def sdk_folder(root: Path) -> Path:
    """What VULKAN_SDK names inside an install."""
    return root / "macOS"


def is_installed(root: Path) -> bool:
    try:
        marked = (root / MARKER).read_text(encoding="utf-8").strip()
    except OSError:
        return False
    return marked == SDK_VERSION and all((sdk_folder(root) / "bin" / tool).is_file() for tool in TOOLS)


def download_file(url: str, path: Path) -> None:
    request = urllib.request.Request(url, headers={"User-Agent": "setup_vulkan_sdk"})
    with urllib.request.urlopen(request, timeout=DOWNLOAD_TIMEOUT_SECONDS) as response, path.open("wb") as file:
        shutil.copyfileobj(response, file)


def file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as file:
        while block := file.read(1 << 20):
            digest.update(block)
    return digest.hexdigest()


def installer_command(unpacked: Path, root: Path) -> list[str]:
    """The unattended install of LunarG's macOS guide; `copy_only=1` keeps every file inside `root`."""
    name = f"vulkansdk-macOS-{SDK_VERSION}"
    installer = unpacked / f"{name}.app" / "Contents" / "MacOS" / name
    return [str(installer), "--root", str(root), "--accept-licenses", "--default-answer", "--confirm-command", "install", "copy_only=1"]


def run_step(command: list[str], runner) -> None:
    """Runs one command with its output on our stderr."""
    print(f"+ {subprocess.list2cmdline(command)}", file=sys.stderr, flush=True)
    try:
        code = runner(command, check=False, stdout=sys.stderr).returncode
    except OSError as error:
        raise SetupError(f"cannot start `{command[0]}`: {error}", 1) from error
    if code != 0:
        raise SetupError(f"`{Path(command[0]).name}` exited with {code}", 1)


def install(root: Path, download=download_file, runner=subprocess.run) -> None:
    """Does nothing when `root` holds the pinned SDK."""
    if is_installed(root):
        print(f"Vulkan SDK {SDK_VERSION} is installed in {root}", file=sys.stderr)
        return
    if root.exists() and (not root.is_dir() or any(root.iterdir())):
        raise SetupError(f"{root} is not empty and holds no finished install of Vulkan SDK {SDK_VERSION} by this script: "
                         f"delete it or name another folder with --root")

    url = SDK_URL.format(version=SDK_VERSION)
    with tempfile.TemporaryDirectory(prefix="bagi-vulkan-sdk-") as temporary:
        archive = Path(temporary) / "vulkansdk.zip"
        unpacked = Path(temporary) / "unpacked"
        print(f"Downloading {url} (about 400 MB)", file=sys.stderr, flush=True)
        try:
            download(url, archive)
        except OSError as error:
            raise SetupError(f"cannot download {url}: {error}", 1) from error
        found = file_sha256(archive)
        if found != SDK_SHA256:
            raise SetupError(f"SHA-256 of {url} is {found}, expected {SDK_SHA256}: nothing was unpacked or run", 1)

        # ditto keeps the executable bits and symlinks of the installer's bundle, which zipfile drops
        run_step(["ditto", "-x", "-k", str(archive), str(unpacked)], runner)
        root.parent.mkdir(parents=True, exist_ok=True)
        run_step(installer_command(unpacked, root), runner)

    missing = [tool for tool in TOOLS if not (sdk_folder(root) / "bin" / tool).is_file()]
    if missing:
        raise SetupError(f"the installer finished, but {sdk_folder(root) / 'bin'} has no {', '.join(missing)}", 1)
    (root / MARKER).write_text(f"{SDK_VERSION}\n", encoding="utf-8")
    print(f"Vulkan SDK {SDK_VERSION} is installed in {root}", file=sys.stderr)


def export_to_github(sdk: Path, environ=os.environ) -> None:
    """Hands the SDK to the later steps of a GitHub Actions job; does nothing elsewhere."""
    for variable, line in (("GITHUB_ENV", f"VULKAN_SDK={sdk}"), ("GITHUB_PATH", str(sdk / "bin"))):
        if path := environ.get(variable):
            with open(path, "a", encoding="utf-8") as file:
                file.write(line + "\n")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=f"Install the Vulkan SDK {SDK_VERSION} (macOS).")
    parser.add_argument("--root", type=Path, help="the folder to install into (default: ~/.cache/bagi-vulkan-sdk/<version>)")
    parser.add_argument("--check", action="store_true", help="exit 0 when the SDK is installed, 1 when not; no network, no change")
    parser.add_argument("--where", action="store_true", help="print the VULKAN_SDK folder; nothing else")
    args = parser.parse_args(argv)

    try:
        if platform.system() != "Darwin":
            raise SetupError(f"only macOS is supported: on {platform.system()} install the Vulkan SDK {SDK_VERSION} or newer from "
                             f"https://vulkan.lunarg.com/sdk/home")
        root = (args.root.expanduser() if args.root else default_root()).resolve()
        if args.where:
            print(sdk_folder(root))
            return 0
        if args.check:
            installed = is_installed(root)
            print(f"Vulkan SDK {SDK_VERSION} is {'' if installed else 'not '}installed in {root}", file=sys.stderr)
            return 0 if installed else 1
        install(root)
        export_to_github(sdk_folder(root))
        print(sdk_folder(root))
        return 0
    except SetupError as error:
        print(f"setup_vulkan_sdk.py: {error}", file=sys.stderr)
        return error.code


if __name__ == "__main__":
    sys.exit(main())
