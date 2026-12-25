"""Tests of tools/web/streamed_split.py and of what package.py publishes of its output. Run: python -m unittest discover tools/web/tests"""

import contextlib
import io
import re
import tempfile
import unittest
from pathlib import Path

from web_fixtures import GAME, write_build_output

import package
import streamed_split

ENGINE_ROOT = "/bagi/engine"
APP_ROOT = "/bagi/app"
WEB_ROOT = "/bagi/web"


def node(*refs: str, body: str = "") -> str:
    children = "".join(f'<node ref="{ref}"/>' for ref in refs)
    return f'<node name="N"><components>{body}</components><children>{children}</children></node>'


def scene(*refs: str, body: str = "") -> str:
    nodes = "".join(f'<node ref="{ref}"/>' for ref in refs)
    return f"<SceneManager><scenes><scene><nodes>{nodes}{body}</nodes></scene></scenes></SceneManager>"


class SplitTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.out = self.root / "bin" / "App.streamed"

    def write(self, path: str, text: str = "") -> None:
        file = self.root / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text(text, encoding="utf-8")

    def arguments(self, cooked: bool = False) -> list[str]:
        args = ["--out", str(self.out)]
        for layer, root in (("engine", ENGINE_ROOT), ("app", APP_ROOT)):
            for folder in ("config", "assets"):
                source = self.root / layer / folder
                shipped = self.root / "cooked" / layer / folder if cooked and folder == "config" else source
                args += ["--split", root, folder, str(shipped), str(source)]
        return args + ["--keep", WEB_ROOT, "config", str(self.root / "web" / "config")]

    def run_split(self, *extra: str, cooked: bool = False) -> tuple[int, str]:
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors), contextlib.redirect_stdout(io.StringIO()):
            code = streamed_split.main(self.arguments(cooked) + list(extra))
        return code, errors.getvalue()

    def index(self) -> str:
        return (self.out / "index.xml").read_text(encoding="utf-8")

    def listed_files(self) -> dict[str, tuple[str, str, int]]:
        """path -> (root, url, size) of the <file> elements of the index that are no child of a <node>."""
        found = re.findall(r'<file path="([^"]*)" root="([^"]*)" url="([^"]*)" size="(\d+)"/>', self.index())
        return {path: (root, url, int(size)) for path, root, url, size in found}

    def node_entries(self) -> dict[str, list[str]]:
        return {ref: re.findall(r'<file path="([^"]*)"/>', body)
                for ref, body in re.findall(r'<node ref="([^"]*)">(.*?)</node>', self.index(), re.DOTALL)}

    def test_the_highest_layer_of_a_path_is_published_under_its_own_name(self):
        self.write("engine/assets/streamed/a.png", "engine")
        self.write("engine/assets/streamed/only engine.png", "1")
        self.write("app/assets/streamed/a.png", "the app")
        self.write("app/assets/preloaded.png", "not streamed")

        self.assertEqual(self.run_split()[0], 0)

        self.assertEqual(self.listed_files(), {
            "assets/streamed/a.png": (APP_ROOT, "streamed/app/assets/streamed/a.png", len("the app")),
            "assets/streamed/only engine.png": (ENGINE_ROOT, "streamed/engine/assets/streamed/only%20engine.png", 1),
        })
        self.assertEqual((self.out / "app/assets/streamed/a.png").read_text(), "the app")
        self.assertFalse((self.out / "engine/assets/streamed/a.png").exists())

    def test_a_file_a_preloaded_overlay_has_is_not_published(self):
        self.write("app/config/streamed/table.xml", "<Table/>")
        self.write("web/config/streamed/table.xml", "<Table web='1'/>")

        self.assertEqual(self.run_split()[0], 0)

        self.assertEqual(self.listed_files(), {})

    def test_excluded_and_hidden_files_are_not_published(self):
        self.write("app/assets/streamed/a.png.artgen.json", "prompt")
        self.write("app/assets/streamed/.DS_Store", "x")

        self.assertEqual(self.run_split("--exclude", "*.artgen.json")[0], 0)

        self.assertEqual(self.listed_files(), {})
        self.assertEqual([path.name for path in self.out.rglob("*")], ["index.xml"])

    def test_a_node_entry_lists_every_streamed_node_file_reached_through_any_other(self):
        self.write("app/config/nodes/group.xml", node("streamed/road"))
        self.write("app/config/streamed/road.xml", node("nodes/inner"))
        self.write("app/config/nodes/inner.xml", node("streamed/part"))
        self.write("engine/config/streamed/part.xml", node())
        self.write("app/config/nodes/alone.xml", node())

        self.assertEqual(self.run_split()[0], 0)

        road = ["config/streamed/part.xml", "config/streamed/road.xml"]
        self.assertEqual(self.node_entries(), {"nodes/group": road, "streamed/road": road,
                                               "nodes/inner": ["config/streamed/part.xml"], "streamed/part": ["config/streamed/part.xml"]})

    def test_a_cycle_of_node_files_ends_and_lists_both(self):
        self.write("app/config/streamed/a.xml", node("streamed/b"))
        self.write("app/config/streamed/b.xml", node("streamed/a"))

        self.assertEqual(self.run_split()[0], 0)

        both = ["config/streamed/a.xml", "config/streamed/b.xml"]
        self.assertEqual(self.node_entries(), {"streamed/a": both, "streamed/b": both})

    def test_a_commented_out_reference_is_none(self):
        self.write("app/config/SceneConfig.xml", scene(body='<!-- <node ref="streamed/a"/> "assets/streamed/x.png" -->'))
        self.write("app/config/streamed/a.xml", '<node name="A"><!-- <node ref="streamed/b"/> --></node>')
        self.write("app/config/streamed/b.xml", node())

        code, errors = self.run_split()

        self.assertEqual(code, 0, errors)
        self.assertEqual(self.node_entries()["streamed/a"], ["config/streamed/a.xml"])

    def test_a_scene_that_asks_for_a_streamed_file_fails_and_leaves_no_index(self):
        cases = {
            "a reference": (scene("streamed/a"), '<node ref="streamed/a">'),
            "through a preloaded node file": (scene("nodes/group"), 'group.xml names <node ref="streamed/a">'),
            "an asset": (scene(body='<node><components><component clip="assets/streamed/x.wav"/></components></node>'),
                         'names "assets/streamed/x.wav"'),
            "an asset of a preloaded node file": (scene("nodes/loud"), 'loud.xml names "assets/streamed/y.wav"'),
        }
        self.write("app/config/nodes/group.xml", node("streamed/a"))
        self.write("app/config/nodes/loud.xml", node(body="<component><clip>assets/streamed/y.wav</clip></component>"))
        self.write("app/config/streamed/a.xml", node())
        self.write("app/config/SceneConfig.xml", scene())
        self.assertEqual(self.run_split()[0], 0)
        for case, (text, expected) in cases.items():
            with self.subTest(case):
                self.write("app/config/SceneConfig.xml", text)
                code, errors = self.run_split()
                self.assertEqual(code, 1)
                self.assertIn(expected, errors)
                self.assertFalse((self.out / "index.xml").exists())

    def test_only_the_scene_config_the_page_reads_is_checked(self):
        self.write("engine/config/SceneConfig.xml", scene("streamed/a"))
        self.write("app/config/SceneConfig.xml", scene())
        self.write("app/config/streamed/a.xml", node())

        code, errors = self.run_split()

        self.assertEqual(code, 0, errors)

    def test_a_cooked_config_lists_the_binary_file_and_reads_the_references_of_its_xml(self):
        self.write("app/config/streamed/road.xml", node("streamed/part"))
        self.write("app/config/streamed/part.xml", node())
        self.write("cooked/app/config/streamed/road.bin", "road")
        self.write("cooked/app/config/streamed/part.bin", "part")

        code, errors = self.run_split(cooked=True)

        self.assertEqual(code, 0, errors)
        self.assertEqual(sorted(self.listed_files()), ["config/streamed/part.bin", "config/streamed/road.bin"])
        self.assertEqual(self.node_entries()["streamed/road"], ["config/streamed/part.bin", "config/streamed/road.bin"])

    def test_a_file_that_is_gone_leaves_the_published_folder(self):
        self.write("app/assets/streamed/a.png", "a")
        self.write("app/assets/streamed/b.png", "b")
        self.run_split()
        (self.root / "app/assets/streamed/b.png").unlink()

        self.run_split()

        self.assertFalse((self.out / "app/assets/streamed/b.png").exists())
        self.assertEqual(list(self.listed_files()), ["assets/streamed/a.png"])


class PackageStreamedTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.build = write_build_output(self.root / "build")
        self.out = self.root / "dist"
        self.names = ("index.xml", "app/assets/streamed/m.glb", "app/assets/streamed/p.png")
        for name in self.names:
            file = self.build / f"{GAME}.streamed" / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(name.encode() * 20)

    def test_the_streamed_files_are_published_listed_and_compressed_where_it_helps(self):
        manifest = package.package(self.build, self.out, brotli_module=None)

        for name in self.names:
            with self.subTest(name):
                published = self.out / "streamed" / name
                self.assertEqual(published.read_bytes(), name.encode() * 20)
                self.assertEqual(manifest["files"][f"streamed/{name}"]["size"], published.stat().st_size)
                self.assertEqual(published.with_name(published.name + ".gz").exists(), not name.endswith(".png"))

    def test_a_later_build_without_streamed_files_removes_them(self):
        package.package(self.build, self.out, brotli_module=None)
        for name in self.names:
            (self.build / f"{GAME}.streamed" / name).unlink()
        for folder in sorted((self.build / f"{GAME}.streamed").rglob("*"), reverse=True):
            folder.rmdir()
        (self.build / f"{GAME}.streamed").rmdir()

        manifest = package.package(self.build, self.out, brotli_module=None)

        self.assertFalse((self.out / "streamed").exists())
        self.assertFalse(any(name.startswith("streamed/") for name in manifest["files"]))


if __name__ == "__main__":
    unittest.main()
