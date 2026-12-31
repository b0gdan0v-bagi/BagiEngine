"""The web page of a project folder of data: what goes into the pack beside the ready player page, what the page takes from the
project, and that the project is only read. The page is package.py's own output over a made-up build; no shader tool runs."""

import gzip
import hashlib
import json
import shutil
import zipfile
from pathlib import Path

import pytest

from export_support import tree, write
from test_data_project import make_project

import data_project
import web_project
import package as web_packager
from package_desktop import PackageError

PNG = web_packager.flat_color_png(64, "#ff0000")
# Project trees and what a page takes from them, which the editor's C++ writer is held to as well
CASES = json.loads((Path(__file__).parent / "web_page_cases.json").read_text(encoding="utf-8"))
APPLICATION = '<root type="Fabric" renderer="Desktop" mode="Editor"><clearColor r="1"/></root>'
ENGINE_SOURCE = "Lit.slang"


def make_engine(root: Path) -> Path:
    write(root / "web" / "config" / "ApplicationConfig.xml", '<root renderer="WebGpu" fallbackRenderer="WebGl" mode="Play"/>')
    write(root / "config" / "shaders" / ENGINE_SOURCE)
    return root


def make_page(root: Path) -> Path:
    build = root / "build"
    write(build / "BagiPlayer.html", "<html><head><title>BagiEngine</title></head><body></body></html>")
    write(build / "BagiPlayer.js", "load('BagiPlayer.data')")
    write(build / "BagiPlayer.wasm")
    write(build / "BagiPlayer.data")
    web_packager.package(build, root / "page", "BagiPlayer", brotli_module=None, threads=False)
    return root / "page"


class Export:
    """A project, the ready page and a cook, each in its place."""

    def __init__(self, root: Path, name: str = "My Game"):
        self.root = root
        self.project = make_project(root / "project", name=name)
        self.engine = make_engine(root / "engine")
        self.page = make_page(root / "player")
        self.staged = root / "staged"
        self.cooked = root / "cooked"
        self.out = root / "out"
        # The engine's layer of the cook, which the page has already
        write(self.cooked / "layer0" / "config" / "shaders" / "Lit.shaderbin", "the engine's")

    def cook(self, name: str) -> None:
        write(self.cooked / "layer2" / "config" / "shaders" / f"{name}.shaderbin", f"cooked {name}")

    def make(self, after_staging=lambda staged: None) -> Path:
        read = data_project.read_project(self.project)
        if self.staged.exists():
            shutil.rmtree(self.staged)
        data_project.stage(read, self.staged, lambda: None)
        after_staging(self.staged)
        return web_project.package(read, self.page, self.staged, self.cooked, self.out, build_dir=self.root / "player" / "build",
                                   engine_dir=self.engine, brotli_module=None)


def unpacked(folder: Path) -> dict[str, bytes]:
    """The pack of a page as web/project_pack.js reads it: path -> bytes."""
    index = json.loads((folder / "project.json").read_text(encoding="utf-8"))
    data = (folder / "project.data").read_bytes()
    files, at = {}, 0
    for file in index["files"]:
        files[file["path"]] = data[at:at + file["size"]]
        at += file["size"]
    assert at == len(data)
    assert len(files) == len(index["files"])
    return files


def test_the_pack_holds_the_project_without_what_no_page_reads(tmp_path):
    export = Export(tmp_path)
    for kept_out in ("AGENTS.md", "PROJECT_NOTES.md", "macos/AppIcon.icns", "permissions.json", "web/config/Web.xml", "dist/old", "assets/.DS_Store",
                     "assets/art/hero.artgen.json", "assets/model.blendsource.json", "config/imgui.ini",
                     "config/shaders/Mine.slang", "config/shaders/Common.slangh"):
        write(export.project / kept_out, "{}")
    write(export.project / "config" / "shaders" / "Mine.shader", "<shader/>")
    export.cook("Mine")
    before = tree(export.project)

    out = export.make(lambda staged: write(staged / ".bagi-backup" / "content-1" / "config" / "A.xml"))

    manifest = (export.project / "project.xml").read_bytes()
    assert unpacked(out) == {
        "/bagi/project/project.xml": manifest,
        "/bagi/project/assets/art/hero.png": b"hero.png",
        "/bagi/project/config/SceneConfig.xml": (export.project / "config" / "SceneConfig.xml").read_bytes(),
        "/bagi/project/config/shaders/Mine.shader": b"<shader/>",
        "/bagi/project/config/shaders/Mine.shaderbin": b"cooked Mine",
    }
    index = json.loads((out / "project.json").read_text(encoding="utf-8"))
    assert (index["format"], index["name"]) == (1, "My Game")
    assert tree(export.project) == before


def test_the_projects_application_config_takes_the_web_renderers(tmp_path):
    export = Export(tmp_path)
    write(export.project / "config" / "ApplicationConfig.xml", APPLICATION)

    text = unpacked(export.make())["/bagi/project/config/ApplicationConfig.xml"].decode()

    assert 'renderer="WebGpu"' in text and 'fallbackRenderer="WebGl"' in text and 'mode="Play"' in text
    assert 'type="Fabric"' in text and '<clearColor r="1"/>' in text


def test_a_source_that_replaces_one_of_the_engines_takes_the_engines_shaders_along(tmp_path):
    export = Export(tmp_path)
    write(export.project / "config" / "shaders" / ENGINE_SOURCE)

    packed = unpacked(export.make(lambda _staged: export.cook("Other")))

    assert packed["/bagi/project/config/shaders/Lit.shaderbin"] == b"the engine's"
    assert packed["/bagi/project/config/shaders/Other.shaderbin"] == b"cooked Other"


def test_a_shader_with_no_cooked_file_is_refused_and_the_old_page_stays(tmp_path):
    export = Export(tmp_path)
    out = export.make()
    before = tree(out)
    write(export.project / "config" / "shaders" / "Mine.shader", "<shader/>")

    with pytest.raises(PackageError, match="Mine.shader has no cooked"):
        export.make()

    assert tree(out) == before
    assert sorted(path.name for path in tmp_path.iterdir() if path.name.startswith("out")) == ["out"]


def test_streamed_files_are_published_beside_the_page_and_listed_in_the_pack(tmp_path):
    export = Export(tmp_path)
    write(export.project / "assets" / "streamed" / "road.bin", "road")
    write(export.project / "config" / "streamed" / "road.xml", "<node/>")

    out = export.make()

    packed = unpacked(out)
    index = packed["/bagi/streamed/index.xml"].decode()
    assert not [path for path in packed if "/streamed/road" in path]
    assert 'path="assets/streamed/road.bin" root="/bagi/project" url="streamed/project/assets/streamed/road.bin" size="4"' in index
    assert (out / "streamed" / "project" / "assets" / "streamed" / "road.bin").read_bytes() == b"road"
    assert (out / "streamed" / "project" / "config" / "streamed" / "road.xml").is_file()
    assert sorted(path.name for path in (out / "streamed").iterdir()) == ["project"]


def test_the_editors_window_layout_under_streamed_is_not_published(tmp_path):
    export = Export(tmp_path)
    write(export.project / "assets" / "streamed" / "road.bin", "road")

    out = export.make(lambda staged: write(staged / "assets" / "streamed" / "imgui.ini", "[Window]"))

    assert "imgui.ini" not in unpacked(out)["/bagi/streamed/index.xml"].decode()
    assert not list((out / "streamed").rglob("imgui.ini"))


def test_a_scene_that_names_a_streamed_file_is_refused_in_the_projects_own_words(tmp_path):
    export = Export(tmp_path)
    write(export.project / "config" / "streamed" / "road.xml", "<node/>")
    write(export.project / "config" / "SceneConfig.xml",
          '<SceneManager><scenes><scene name="Menu"><node ref="streamed/road"/></scene></scenes></SceneManager>')

    with pytest.raises(PackageError) as refused:
        export.make()

    assert 'names <node ref="streamed/road">' in str(refused.value)
    assert str(export.project.resolve() / "config" / "SceneConfig.xml") in str(refused.value)
    assert not export.out.exists()


@pytest.mark.parametrize("app, title, shown, icons", [
    # No app.json: the manifest's name, which is text and no markup
    (None, "Ann &amp; Bo", "Ann & Bo", ["apple-touch-icon.png", "icon-192.png", "icon-512.png"]),
    ({"name": "Shown <1>", "icons": [{"src": "own.png"}]}, "Shown &lt;1&gt;", "Shown <1>", ["apple-touch-icon.png", "own.png"]),
])
def test_the_page_is_named_and_drawn_by_the_project(tmp_path, app, title, shown, icons):
    export = Export(tmp_path, name="Ann &amp; Bo")
    if app:
        write(export.project / "web" / "app.json", json.dumps(app))
        (export.project / "web" / "own.png").write_bytes(PNG)

    out = export.make()

    assert f"<title>{title}</title>" in (out / "index.html").read_text(encoding="utf-8")
    assert json.loads((out / "manifest.webmanifest").read_text(encoding="utf-8"))["name"] == shown
    assert sorted(path.name for path in (out / "icons").iterdir()) == icons


def test_the_manifest_lists_the_page_as_it_is_on_disk(tmp_path):
    export = Export(tmp_path)
    write(export.project / "web" / "app.json", json.dumps({"icons": [{"src": "own.png"}]}))
    (export.project / "web" / "own.png").write_bytes(PNG)
    write(export.project / "assets" / "streamed" / "road.bin", "road")

    out = export.make()

    manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
    on_disk = {path.relative_to(out).as_posix() for path in out.rglob("*") if path.is_file()}
    on_disk -= {"manifest.json", "bagi-package.txt", "My Game-web.zip"}
    assert set(manifest["files"]) == {name for name in on_disk if not name.endswith((".gz", ".br"))}
    for name, entry in manifest["files"].items():
        data = (out / name).read_bytes()
        assert (entry["size"], entry["sha256"]) == (len(data), hashlib.sha256(data).hexdigest()), name
    assert manifest["threads"] is False
    assert gzip.decompress((out / "index.html.gz").read_bytes()) == (out / "index.html").read_bytes()
    assert (out / "bagi-package.txt").read_text(encoding="utf-8").splitlines()[0] == "index.html"


def test_the_zip_holds_the_page_with_index_html_at_its_root(tmp_path):
    export = Export(tmp_path)

    out = export.make()

    with zipfile.ZipFile(out / "My Game-web.zip") as archive:
        held = {name: archive.read(name) for name in archive.namelist()}
    page = tree(out)
    for left_out in ("bagi-package.txt", "My Game-web.zip"):
        del page[left_out]
    assert held == {name: data for name, data in page.items() if data is not None}
    assert "index.html" in held


def test_an_output_folder_of_the_engines_web_overlay_is_refused(tmp_path):
    export = Export(tmp_path)
    export.out = export.engine / "web" / "config" / "page"

    with pytest.raises(PackageError, match="inside the content folder"):
        export.make()


def write_case(folder: Path, case: dict) -> None:
    """The project of a shared case, byte for byte."""
    folder.mkdir()
    for name, text in case.get("files", {}).items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(text.encode("utf-8"))
    for name, size in case.get("pngs", {}).items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(web_packager.flat_color_png(size, "#ff0000"))


@pytest.mark.parametrize("case", CASES["streamed"], ids=lambda case: case["name"])
def test_the_streamed_split_gives_the_shared_cases(tmp_path, case):
    folder = tmp_path.resolve() / "project"
    write_case(folder, case)
    project = data_project.Project(folder, "Game", "Menu", "Game")
    data_project.stage(project, tmp_path / "staged", lambda: None)

    if "refused" in case:
        with pytest.raises(PackageError) as refused:
            web_project._publish_streamed(project, tmp_path / "staged", tmp_path / "work")
        assert str(refused.value).replace("\\", "/") == case["refused"].replace("{project}", folder.as_posix())
        return

    published, index = web_project._publish_streamed(project, tmp_path / "staged", tmp_path / "work")

    assert sorted(file.relative_to(published.parent).as_posix() for file in published.rglob("*") if file.is_file()) == case["published"]
    # Text mode ends the lines of the index with \r\n on Windows
    assert (index or b"").decode("utf-8").replace("\r\n", "\n") == case["index"]


@pytest.mark.parametrize("case", CASES["webApp"], ids=lambda case: case["name"])
def test_the_web_app_file_gives_the_shared_cases(tmp_path, case):
    folder = tmp_path / "project"
    write_case(folder, case)
    if "app" in case:
        (folder / "web").mkdir(exist_ok=True)
        (folder / "web" / "app.json").write_bytes(case["app"].encode("utf-8"))
    app_file = folder / web_project.APP_FILE
    app_file = app_file if app_file.is_file() else None

    if "refused" in case:
        with pytest.raises(web_packager.PackageError) as refused:
            web_packager.read_app_file(app_file, "Game")
        assert case["refused"] in str(refused.value)
        return

    settings = web_packager.read_app_file(app_file, case.get("defaultName", "Game"))
    page = tmp_path / "page"
    page.mkdir()
    written = web_packager.write_web_app(page, settings)

    assert json.loads((page / web_packager.WEB_MANIFEST_NAME).read_text(encoding="utf-8")) == case["manifest"]
    sizes = {file.name: web_packager.png_size(file.read_bytes()) for file in (page / web_packager.ICONS_FOLDER).iterdir()}
    assert sizes == {name: (side, side) for name, side in case["icons"].items()}
    assert sorted(written) == sorted([web_packager.WEB_MANIFEST_NAME, *(f"{web_packager.ICONS_FOLDER}/{name}" for name in sizes)])
