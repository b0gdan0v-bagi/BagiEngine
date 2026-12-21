#!/usr/bin/env python3
"""
Install the pinned LunarG Vulkan SDK on a machine that has none (a CI runner), into a folder named after its version outside every
checkout: `~/.cache/bagi-vulkan-sdk/<version>` (Windows: `%LOCALAPPDATA%\\bagi-vulkan-sdk\\<version>`). macOS and Windows.

    python3 CI/scripts/setup_vulkan_sdk.py               # install when it is missing; prints the VULKAN_SDK folder
    python3 CI/scripts/setup_vulkan_sdk.py --root <dir>  # install into <dir> instead
    python3 CI/scripts/setup_vulkan_sdk.py --check       # exit 0 when it is installed, 1 when not; no network, no change
    python3 CI/scripts/setup_vulkan_sdk.py --where       # print the VULKAN_SDK folder; nothing else

Stdout holds only the VULKAN_SDK folder (macOS `<root>/macOS`, Windows `<root>`; its `bin` / `Bin` has `glslc`, `slangc`,
`spirv-cross`), so a shell can take it into a variable; everything else goes to stderr. Under GitHub Actions the folder is also
appended to the files of `GITHUB_ENV` (as `VULKAN_SDK`) and `GITHUB_PATH` (its tools folder), for the later steps of the job.

`SDK_VERSION` and the SHA-256 constants move together: each hash is the one LunarG publishes at
https://sdk.lunarg.com/sdk/sha/<version>/<mac or windows>/<file>.txt, and nothing is unpacked or run before every download has its
hash. The installer gets `copy_only=1`, so it only copies its files: nothing into `/usr/local` or the registry. LunarG's Windows SDK has
no `vulkan-1.dll`, and a machine without a GPU driver has none either: it is taken from the Vulkan Runtime Components of the same
version into `<VULKAN_SDK>\\Bin`, where the build looks for it. The Windows installer needs an elevated prompt.

A folder counts as installed only when this script finished an install of the pinned version there; a folder with other files is
refused, not overwritten. The downloads go to a temporary folder (`TMPDIR`, Windows `TEMP`). Standard library only. Exit code:
0 done (or installed, with `--check`), 1 not installed (`--check`) or the install failed, 2 the machine or the folder cannot take it.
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
import zipfile
from pathlib import Path

# Not older than the SDK the engine names for its oldest slangc (kMinSlangcVulkanSdk, BECore/Renderer/Shader/ShaderToolRun.h)
SDK_VERSION = "1.4.363.0"
MACOS_SDK_SHA256 = "163431e0203c8215286a17cf393643ce6b951f77d1b4f74ab30821a1f0beb09b"
WINDOWS_SDK_SHA256 = "94a82d378f7a5e3e54c9db7d2fb7016af136e14ac0a18dbf0f2f67a36352d141"
WINDOWS_RUNTIME_SHA256 = "a25a927aa8b9f0371048f1861cf88ac3b9bc9b1fb332c42d897c8ab32695769a"
DOWNLOAD_URL = "https://sdk.lunarg.com/sdk/download/{version}/{file}"
MACOS_SDK_FILE = "mac/vulkansdk-macos-{version}.zip"
WINDOWS_SDK_FILE = "windows/vulkansdk-windows-X64-{version}.exe"
WINDOWS_RUNTIME_FILE = "windows/VulkanRT-X64-{version}-Components.zip"
RUNTIME_LOADER_MEMBER = "VulkanRT-X64-{version}-Components/x64/vulkan-1.dll"
SYSTEMS = ("Darwin", "Windows")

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


def default_root(system: str, environ=os.environ) -> Path:
    if system == "Windows":
        local = environ.get("LOCALAPPDATA")
        cache = Path(local) if local else Path.home() / "AppData" / "Local"
    else:
        home = environ.get("HOME")
        cache = (Path(home) if home else Path.home()) / ".cache"
    return cache / CACHE_FOLDER / SDK_VERSION


def sdk_folder(root: Path, system: str) -> Path:
    """What VULKAN_SDK names inside an install."""
    return root if system == "Windows" else root / "macOS"


def tools_folder(root: Path, system: str) -> Path:
    return sdk_folder(root, system) / ("Bin" if system == "Windows" else "bin")


def missing_files(root: Path, system: str) -> list[Path]:
    """What a build takes from the SDK and `root` does not hold."""
    folder = tools_folder(root, system)
    if system == "Windows":
        needed = [folder / f"{tool}.exe" for tool in TOOLS]
        needed += [folder / "vulkan-1.dll", sdk_folder(root, system) / "Lib" / "vulkan-1.lib"]
    else:
        needed = [folder / tool for tool in TOOLS]
    return [path for path in needed if not path.is_file()]


def is_installed(root: Path, system: str) -> bool:
    try:
        marked = (root / MARKER).read_text(encoding="utf-8").strip()
    except OSError:
        return False
    return marked == SDK_VERSION and not missing_files(root, system)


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


def installer_command(installer: Path, root: Path) -> list[str]:
    """The unattended install of LunarG's getting-started guides; `copy_only=1` keeps every file inside `root`."""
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


def fetch(file: str, sha256: str, folder: Path, download) -> Path:
    """Downloads one of LunarG's files into `folder` and refuses it when its hash is not the pinned one."""
    url = DOWNLOAD_URL.format(version=SDK_VERSION, file=file.format(version=SDK_VERSION))
    path = folder / url.rsplit("/", 1)[1]
    print(f"Downloading {url}", file=sys.stderr, flush=True)
    try:
        download(url, path)
    except OSError as error:
        raise SetupError(f"cannot download {url}: {error}", 1) from error
    found = file_sha256(path)
    if found != sha256:
        raise SetupError(f"SHA-256 of {url} is {found}, expected {sha256}: nothing was unpacked or run", 1)
    return path


def install_macos(root: Path, temporary: Path, download, runner) -> None:
    archive = fetch(MACOS_SDK_FILE, MACOS_SDK_SHA256, temporary, download)
    unpacked = temporary / "unpacked"
    # ditto keeps the executable bits and symlinks of the installer's bundle, which zipfile drops
    run_step(["ditto", "-x", "-k", str(archive), str(unpacked)], runner)
    name = f"vulkansdk-macOS-{SDK_VERSION}"
    root.parent.mkdir(parents=True, exist_ok=True)
    run_step(installer_command(unpacked / f"{name}.app" / "Contents" / "MacOS" / name, root), runner)


def install_windows(root: Path, temporary: Path, download, runner) -> None:
    installer = fetch(WINDOWS_SDK_FILE, WINDOWS_SDK_SHA256, temporary, download)
    runtime = fetch(WINDOWS_RUNTIME_FILE, WINDOWS_RUNTIME_SHA256, temporary, download)
    root.parent.mkdir(parents=True, exist_ok=True)
    run_step(installer_command(installer, root), runner)

    member = RUNTIME_LOADER_MEMBER.format(version=SDK_VERSION)
    try:
        with zipfile.ZipFile(runtime) as components:
            loader = components.read(member)
    except (KeyError, zipfile.BadZipFile) as error:
        raise SetupError(f"cannot take {member} out of {runtime.name}: {error}", 1) from error
    folder = tools_folder(root, "Windows")
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "vulkan-1.dll").write_bytes(loader)


def install(root: Path, system: str, download=download_file, runner=subprocess.run) -> None:
    """Does nothing when `root` holds the pinned SDK."""
    if is_installed(root, system):
        print(f"Vulkan SDK {SDK_VERSION} is installed in {root}", file=sys.stderr)
        return
    if root.exists() and (not root.is_dir() or any(root.iterdir())):
        raise SetupError(f"{root} is not empty and holds no finished install of Vulkan SDK {SDK_VERSION} by this script: "
                         f"delete it or name another folder with --root")

    temporary = Path(tempfile.mkdtemp(prefix="bagi-vulkan-sdk-"))
    try:
        (install_windows if system == "Windows" else install_macos)(root, temporary, download, runner)
    finally:
        # Windows keeps a file that a leftover process of the installer still holds: not a reason to fail a finished install
        shutil.rmtree(temporary, ignore_errors=True)

    if missing := missing_files(root, system):
        raise SetupError(f"the installer finished, but {root} has no {', '.join(str(path.relative_to(root)) for path in missing)}", 1)
    (root / MARKER).write_text(f"{SDK_VERSION}\n", encoding="utf-8")
    print(f"Vulkan SDK {SDK_VERSION} is installed in {root}", file=sys.stderr)


def export_to_github(root: Path, system: str, environ=os.environ) -> None:
    """Hands the SDK to the later steps of a GitHub Actions job; does nothing elsewhere."""
    lines = (("GITHUB_ENV", f"VULKAN_SDK={sdk_folder(root, system)}"), ("GITHUB_PATH", str(tools_folder(root, system))))
    for variable, line in lines:
        if path := environ.get(variable):
            with open(path, "a", encoding="utf-8") as file:
                file.write(line + "\n")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=f"Install the Vulkan SDK {SDK_VERSION} (macOS, Windows).")
    parser.add_argument("--root", type=Path, help="the folder to install into (default: ~/.cache/bagi-vulkan-sdk/<version>, "
                                                  "on Windows under %%LOCALAPPDATA%%)")
    parser.add_argument("--check", action="store_true", help="exit 0 when the SDK is installed, 1 when not; no network, no change")
    parser.add_argument("--where", action="store_true", help="print the VULKAN_SDK folder; nothing else")
    args = parser.parse_args(argv)

    try:
        system = platform.system()
        if system not in SYSTEMS:
            raise SetupError(f"only macOS and Windows are supported: on {system} install the Vulkan SDK {SDK_VERSION} or newer from "
                             f"https://vulkan.lunarg.com/sdk/home")
        root = (args.root.expanduser() if args.root else default_root(system)).resolve()
        if args.where:
            print(sdk_folder(root, system))
            return 0
        if args.check:
            installed = is_installed(root, system)
            print(f"Vulkan SDK {SDK_VERSION} is {'' if installed else 'not '}installed in {root}", file=sys.stderr)
            return 0 if installed else 1
        install(root, system)
        export_to_github(root, system)
        print(sdk_folder(root, system))
        return 0
    except SetupError as error:
        print(f"setup_vulkan_sdk.py: {error}", file=sys.stderr)
        return error.code


if __name__ == "__main__":
    sys.exit(main())
