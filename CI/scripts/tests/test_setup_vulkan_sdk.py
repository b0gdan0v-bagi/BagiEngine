"""setup_vulkan_sdk.py: nothing is downloaded and no installer runs; the download and the commands are injected."""

import hashlib
import re
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

ENGINE = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE / "CI" / "scripts"))

import setup_vulkan_sdk  # noqa: E402

ARCHIVE = b"the pinned archive"


class Fakes:
    """A download that writes `content` and a runner whose installer leaves the tools under its `--root`."""

    def __init__(self, content: bytes = ARCHIVE):
        self.content = content
        self.downloads = []
        self.commands = []

    def download(self, url: str, path: Path) -> None:
        self.downloads.append(url)
        path.write_bytes(self.content)

    def run(self, command, **_kwargs):
        self.commands.append(command)
        if "--root" in command:
            bin_folder = Path(command[command.index("--root") + 1]) / "macOS" / "bin"
            bin_folder.mkdir(parents=True)
            for tool in setup_vulkan_sdk.TOOLS:
                (bin_folder / tool).write_text("")
        return SimpleNamespace(returncode=0)


@pytest.fixture(autouse=True)
def pinned_archive(monkeypatch):
    monkeypatch.setattr(setup_vulkan_sdk, "SDK_SHA256", hashlib.sha256(ARCHIVE).hexdigest())


def test_a_wrong_hash_runs_nothing(tmp_path):
    fakes = Fakes(content=b"another archive")
    root = tmp_path / "sdk"

    with pytest.raises(setup_vulkan_sdk.SetupError, match="SHA-256"):
        setup_vulkan_sdk.install(root, fakes.download, fakes.run)

    assert fakes.commands == []
    assert not root.exists()


def test_an_installed_root_is_left_alone(tmp_path):
    root = tmp_path / "sdk"
    setup_vulkan_sdk.install(root, Fakes().download, Fakes().run)
    again = Fakes()

    setup_vulkan_sdk.install(root, again.download, again.run)

    assert again.downloads == [] and again.commands == []


def test_a_folder_without_a_finished_install_is_refused(tmp_path):
    root = tmp_path / "sdk"
    bin_folder = root / "macOS" / "bin"
    bin_folder.mkdir(parents=True)
    for tool in setup_vulkan_sdk.TOOLS:
        (bin_folder / tool).write_text("")
    fakes = Fakes()

    with pytest.raises(setup_vulkan_sdk.SetupError, match="not empty"):
        setup_vulkan_sdk.install(root, fakes.download, fakes.run)

    assert fakes.downloads == [] and fakes.commands == []


def test_the_installer_needs_no_system_folders(tmp_path):
    fakes = Fakes()

    setup_vulkan_sdk.install(tmp_path / "sdk", fakes.download, fakes.run)

    installer = fakes.commands[-1]
    assert "copy_only=1" in installer
    assert "sudo" not in installer


def test_a_github_job_gets_vulkan_sdk_and_its_bin(tmp_path, monkeypatch, capsys):
    environment, path = tmp_path / "env", tmp_path / "path"
    environment.write_text("EARLIER=1\n")
    monkeypatch.setenv("GITHUB_ENV", str(environment))
    monkeypatch.setenv("GITHUB_PATH", str(path))
    monkeypatch.setattr(setup_vulkan_sdk.platform, "system", lambda: "Darwin")
    monkeypatch.setattr(setup_vulkan_sdk, "install", lambda root: None)
    sdk = tmp_path.resolve() / "sdk" / "macOS"

    assert setup_vulkan_sdk.main(["--root", str(tmp_path / "sdk")]) == 0

    assert capsys.readouterr().out == f"{sdk}\n"
    assert environment.read_text() == f"EARLIER=1\nVULKAN_SDK={sdk}\n"
    assert path.read_text() == f"{sdk / 'bin'}\n"


def test_the_pinned_sdk_carries_the_slangc_the_engine_needs():
    header = (ENGINE / "src" / "Modules" / "BECore" / "Renderer" / "Shader" / "ShaderToolRun.h").read_text(encoding="utf-8")
    needed = re.search(r'kMinSlangcVulkanSdk = "([\d.]+)"', header).group(1)

    assert [int(part) for part in setup_vulkan_sdk.SDK_VERSION.split(".")] >= [int(part) for part in needed.split(".")]
