"""setup_vulkan_sdk.py: nothing is downloaded and no installer runs; the OS, the download and the commands are injected."""

import hashlib
import io
import re
import sys
import zipfile
from pathlib import Path
from types import SimpleNamespace

import pytest

ENGINE = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE / "CI" / "scripts"))

import setup_vulkan_sdk  # noqa: E402

ARCHIVE = b"the pinned archive"
INSTALLER = b"the pinned installer"
LOADER = b"the x64 loader"
VERSION = setup_vulkan_sdk.SDK_VERSION


def runtime_zip(*members: tuple[str, bytes]) -> bytes:
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w") as archive:
        for name, content in members:
            archive.writestr(f"VulkanRT-X64-{VERSION}-Components/{name}", content)
    return buffer.getvalue()


RUNTIME = runtime_zip(("x86/vulkan-1.dll", b"the x86 loader"), ("x64/vulkan-1.dll", LOADER), ("x64/vulkaninfo.exe", b"a tool"))
DOWNLOADS = {".zip": ARCHIVE, ".exe": INSTALLER, "Components.zip": RUNTIME}


class Fakes:
    """A download that writes the pinned content (`replaced` changes it by the end of a URL) and a runner whose installer leaves
    under its `--root` what LunarG's installer of that OS does."""

    def __init__(self, replaced: dict[str, bytes] | None = None):
        self.replaced = replaced or {}
        self.downloads = []
        self.commands = []

    def download(self, url: str, path: Path) -> None:
        self.downloads.append(url)
        kind = "Components.zip" if url.endswith("Components.zip") else Path(url).suffix
        path.write_bytes(self.replaced.get(kind, DOWNLOADS[kind]))

    def run(self, command, **_kwargs):
        self.commands.append(command)
        if "--root" in command:
            root = Path(command[command.index("--root") + 1])
            if command[0].endswith(".exe"):
                files = [f"Bin/{tool}.exe" for tool in setup_vulkan_sdk.TOOLS] + ["Lib/vulkan-1.lib"]
            else:
                files = [f"macOS/bin/{tool}" for tool in setup_vulkan_sdk.TOOLS]
            for file in files:
                (root / file).parent.mkdir(parents=True, exist_ok=True)
                (root / file).write_text("")
        return SimpleNamespace(returncode=0)


@pytest.fixture(autouse=True)
def pinned_downloads(monkeypatch):
    for name, content in (("MACOS_SDK_SHA256", ARCHIVE), ("WINDOWS_SDK_SHA256", INSTALLER), ("WINDOWS_RUNTIME_SHA256", RUNTIME)):
        monkeypatch.setattr(setup_vulkan_sdk, name, hashlib.sha256(content).hexdigest())


def install(root: Path, system: str, fakes: Fakes) -> None:
    setup_vulkan_sdk.install(root, system, fakes.download, fakes.run)


@pytest.mark.parametrize(("system", "wrong"), [("Darwin", ".zip"), ("Windows", ".exe"), ("Windows", "Components.zip")])
def test_a_wrong_hash_runs_and_unpacks_nothing(tmp_path, system, wrong):
    fakes = Fakes({wrong: b"another file"})
    root = tmp_path / "sdk"

    with pytest.raises(setup_vulkan_sdk.SetupError, match="SHA-256"):
        install(root, system, fakes)

    assert fakes.commands == []
    assert not root.exists()


@pytest.mark.parametrize("system", setup_vulkan_sdk.SYSTEMS)
def test_an_installed_root_is_left_alone(tmp_path, system):
    root = tmp_path / "sdk"
    install(root, system, Fakes())
    again = Fakes()

    install(root, system, again)

    assert again.downloads == [] and again.commands == []


def test_a_folder_without_a_finished_install_is_refused(tmp_path):
    root = tmp_path / "sdk"
    bin_folder = root / "macOS" / "bin"
    bin_folder.mkdir(parents=True)
    for tool in setup_vulkan_sdk.TOOLS:
        (bin_folder / tool).write_text("")
    fakes = Fakes()

    with pytest.raises(setup_vulkan_sdk.SetupError, match="not empty"):
        install(root, "Darwin", fakes)

    assert fakes.downloads == [] and fakes.commands == []


@pytest.mark.parametrize("system", setup_vulkan_sdk.SYSTEMS)
def test_the_installer_needs_no_system_folders(tmp_path, system):
    fakes = Fakes()

    install(tmp_path / "sdk", system, fakes)

    installer = fakes.commands[-1]
    assert "copy_only=1" in installer
    assert "sudo" not in installer


def test_windows_gets_the_x64_loader_and_nothing_else_of_the_runtime(tmp_path):
    root = tmp_path / "sdk"

    install(root, "Windows", Fakes())

    assert (root / "Bin" / "vulkan-1.dll").read_bytes() == LOADER
    assert sorted(path.name for path in root.rglob("*.dll")) == ["vulkan-1.dll"]
    assert not list(root.rglob("vulkaninfo*"))


def test_a_runtime_without_the_x64_loader_is_not_installed(tmp_path, monkeypatch):
    runtime = runtime_zip(("x86/vulkan-1.dll", b"the x86 loader"))
    monkeypatch.setattr(setup_vulkan_sdk, "WINDOWS_RUNTIME_SHA256", hashlib.sha256(runtime).hexdigest())

    with pytest.raises(setup_vulkan_sdk.SetupError, match="x64/vulkan-1.dll"):
        install(tmp_path / "sdk", "Windows", Fakes({"Components.zip": runtime}))

    assert not setup_vulkan_sdk.is_installed(tmp_path / "sdk", "Windows")


def test_a_windows_install_without_the_loader_is_not_installed(tmp_path):
    root = tmp_path / "sdk"
    install(root, "Windows", Fakes())

    (root / "Bin" / "vulkan-1.dll").unlink()

    assert not setup_vulkan_sdk.is_installed(root, "Windows")


@pytest.mark.parametrize(("system", "folder", "tools"), [("Darwin", "macOS", "macOS/bin"), ("Windows", "", "Bin")])
def test_a_github_job_gets_vulkan_sdk_and_its_tools(tmp_path, monkeypatch, capsys, system, folder, tools):
    environment, path = tmp_path / "env", tmp_path / "path"
    environment.write_text("EARLIER=1\n")
    monkeypatch.setenv("GITHUB_ENV", str(environment))
    monkeypatch.setenv("GITHUB_PATH", str(path))
    monkeypatch.setattr(setup_vulkan_sdk.platform, "system", lambda: system)
    monkeypatch.setattr(setup_vulkan_sdk, "install", lambda root, system: None)
    root = tmp_path.resolve() / "sdk"

    assert setup_vulkan_sdk.main(["--root", str(root)]) == 0

    assert capsys.readouterr().out == f"{root / folder}\n"
    assert environment.read_text() == f"EARLIER=1\nVULKAN_SDK={root / folder}\n"
    assert path.read_text() == f"{root / tools}\n"


def test_the_default_root_on_windows_is_under_localappdata(tmp_path):
    root = setup_vulkan_sdk.default_root("Windows", {"LOCALAPPDATA": str(tmp_path)})

    assert root == tmp_path / "bagi-vulkan-sdk" / VERSION


def test_without_localappdata_the_default_root_is_still_the_folder_the_workflow_caches():
    root = setup_vulkan_sdk.default_root("Windows", {})

    assert root == Path.home() / "AppData" / "Local" / "bagi-vulkan-sdk" / VERSION


def test_the_pinned_sdk_carries_the_slangc_the_engine_needs():
    header = (ENGINE / "src" / "Modules" / "BECore" / "Renderer" / "Shader" / "ShaderToolRun.h").read_text(encoding="utf-8")
    needed = re.search(r'kMinSlangcVulkanSdk = "([\d.]+)"', header).group(1)

    assert [int(part) for part in VERSION.split(".")] >= [int(part) for part in needed.split(".")]
