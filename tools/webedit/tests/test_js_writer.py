"""The writer of the edits package in the page, web/edits_package.js, against the reference of tools/webedit/edits_package.py: the
bytes node writes are read by `read_package` and compared with `write_package`'s for the same input, the hashes and the path rules
agree with Python's, and a zip the page wrote is applied by `apply_edits.main` to a temporary git repository. Skipped without node.

    python3 -m unittest discover tools/webedit/tests -p test_js_writer.py
"""

import base64
import contextlib
import hashlib
import io
import json
import os
import random
import re
import shutil
import subprocess
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest import mock

from edits_fixtures import GAME, GAME_CMAKE, commit_all, init_repository, write_files

import apply_edits
import edits_package
from edits_package import PackageError, check_distinct_paths, check_path, read_package, write_package

ENGINE_DIR = Path(__file__).resolve().parents[3]
WRITER_FILE = ENGINE_DIR / "web" / "edits_package.js"
NODE = shutil.which("node")

# Takes a request (a JSON file), runs the page script the way the module would load it, and answers with JSON on stdout. A zip is
# written to the path the request names, so Python reads the bytes node made and not a copy that went through text.
NODE_DRIVER = r"""
const fs = require("fs");
const source = fs.readFileSync(process.argv[2], "utf8");
const request = JSON.parse(fs.readFileSync(process.argv[3], "utf8"));
const out = process.argv[4];

function load(window, pthread) {
    return new Function("window", "ENVIRONMENT_IS_PTHREAD", source + "\nreturn bagiEditsPackage;")(window ? {} : undefined, pthread);
}
const api = load(true, undefined);
const answer = {};
if (request.loads) {
    answer.loads = [load(false, undefined), load(true, true), load(true, false), load(true, undefined)].map((one) => one === null);
}
if (request.limits) {
    answer.limits = api.limits;
}
if (request.hashes) {
    answer.hashes = request.hashes.map((text) => {
        const bytes = new Uint8Array(Buffer.from(text, "base64"));
        return {sha256: api.sha256Hex(bytes), crc32: api.crc32(bytes)};
    });
}
if (request.paths) {
    answer.paths = request.paths.map((path) => api.checkPath(path));
}
if (request.distinct) {
    answer.distinct = request.distinct.map((paths) => api.checkDistinct(paths));
}
if (request.packages) {
    answer.packages = request.packages.map((item, index) => {
        const spec = Object.assign({}, item.spec);
        if (spec.contentVersion === "$NaN") {
            spec.contentVersion = NaN;  // JSON has no NaN
        }
        spec.files = item.spec.files.map((file) => {
            if (file.fakeLength !== undefined) {
                return {path: file.path, data: {length: file.fakeLength, BYTES_PER_ELEMENT: 1}};
            }
            return {path: file.path, data: file.b64 === undefined ? "not bytes" : new Uint8Array(Buffer.from(file.b64, "base64"))};
        });
        const result = api.build(spec);
        if (result.error !== undefined) {
            return {error: result.error};
        }
        fs.writeFileSync(out + "/" + index + ".zip", result.bytes);
        return {zip: index + ".zip"};
    });
}
process.stdout.write(JSON.stringify(answer));
"""


def b64(data: bytes) -> str:
    return base64.b64encode(data).decode("ascii")


def every_byte_value() -> bytes:
    return bytes(range(256)) * 3


@unittest.skipUnless(NODE, "node is not on PATH")
class WriterTestCase(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory(prefix="bagi_writer_")
        self.addCleanup(self._temp.cleanup)
        self.temp = Path(self._temp.name)

    def node(self, request: dict) -> dict:
        folder = self.temp / "node"
        folder.mkdir(exist_ok=True)
        driver = folder / "driver.js"
        driver.write_text(NODE_DRIVER, encoding="utf-8")
        request_file = folder / "request.json"
        request_file.write_text(json.dumps(request), encoding="utf-8")
        done = subprocess.run([NODE, str(driver), str(WRITER_FILE), str(request_file), str(folder)], capture_output=True,
                              text=True, encoding="utf-8", check=False)
        self.assertEqual(done.returncode, 0, done.stderr)
        return json.loads(done.stdout)

    def written(self, spec_files: dict[str, bytes], **spec) -> tuple[dict, Path | None]:
        """The result of `build` for the files ({path: bytes}) and the keys of `spec`, and the zip it made (None on an error)."""
        spec = {"game": GAME, "contentVersion": 1, **spec}
        spec["files"] = [{"path": path, "b64": b64(data)} for path, data in spec_files.items()]
        result = self.node({"packages": [{"spec": spec}]})["packages"][0]
        return result, (self.temp / "node" / result["zip"]) if "zip" in result else None


class TheFileTest(unittest.TestCase):
    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_file_is_valid_javascript(self):
        done = subprocess.run([NODE, "--check", str(WRITER_FILE)], capture_output=True, text=True, check=False)
        self.assertEqual(done.returncode, 0, done.stderr)

    def test_it_defines_one_global_and_logs_nothing(self):
        text = WRITER_FILE.read_text(encoding="utf-8")
        self.assertEqual(re.findall(r"^(?:var|let|const|function) (\w+)", text, re.MULTILINE), ["bagiEditsPackage"])
        self.assertNotIn("console.", text)
        self.assertNotRegex(text, r"(?i)mahjong|match3")


class LoadAndLimitsTest(WriterTestCase):
    def test_it_is_null_in_a_thread_worker_and_without_a_window_and_a_page_has_it(self):
        self.assertEqual(self.node({"loads": True})["loads"], [True, True, False, False])

    def test_the_limits_are_those_of_the_python_module(self):
        limits = self.node({"limits": True})["limits"]
        self.assertEqual(limits, {
            "maxFiles": edits_package.MAX_FILES,
            "maxFileBytes": edits_package.MAX_FILE_BYTES,
            "maxTotalBytes": edits_package.MAX_TOTAL_BYTES,
            "maxPageChars": edits_package.MAX_PAGE_CHARS,
            "maxContentVersion": edits_package.MAX_CONTENT_VERSION,
        })


class HashTest(WriterTestCase):
    def test_sha256_and_crc32_agree_with_hashlib_and_zlib(self):
        random_block = random.Random(7).randbytes(70000)
        # The lengths around the padding: a block and a half is where one block of padding turns into two
        inputs = [b"", b"a", b"abc", b"The quick brown fox jumps over the lazy dog", random_block, every_byte_value(),
                  *(bytes(index % 251 for index in range(length)) for length in (54, 55, 56, 57, 63, 64, 65, 119, 120, 128))]
        answers = self.node({"hashes": [b64(data) for data in inputs]})["hashes"]
        for data, answer in zip(inputs, answers):
            self.assertEqual(answer["sha256"], hashlib.sha256(data).hexdigest(), len(data))
            self.assertEqual(answer["crc32"], zlib.crc32(data), len(data))

    def test_the_standard_vectors(self):
        answers = self.node({"hashes": [b64(b""), b64(b"abc"), b64(b"123456789")]})["hashes"]
        self.assertEqual(answers[0]["sha256"], "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")
        self.assertEqual(answers[1]["sha256"], "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
        self.assertEqual(answers[0]["crc32"], 0)
        self.assertEqual(answers[2]["crc32"], 0xCBF43926)


VALID_PATHS = ["config/a.xml", "assets/sprites/a.png", "config/sub dir/b c.xml", "config/\u00e9.xml", "config/a.b", "assets/x/y/z.bin",
               "config/\U0001F600.xml", "config/.hidden", "config/a b.xml"]
INVALID_PATHS = [
    "", "a", "config", "config/", "assets", "config/a\\b", "config/a:b", "config/a\x01", "config/a\x1f", "config/a\x7f", "config/a\n",
    "config/a.", "config/a ", "config/ /a", "config/./a", "config/../a", "config//a", "/config/a", "other/a", "Config/a", "config/a/",
    "config/...", "config/ ", "config/a /b", "config/a./b", "C:/config/a", "config/a\tb", "./config/a", "config/..",
]
DISTINCT_BATCHES = [
    [], ["config/a"], ["config/a", "config/b"], ["config/a", "config/A"], ["config/a", "config/a/b"], ["config/a/b", "config/a"],
    ["config/a/b", "config/A/c", "config/z"], ["config/ss", "config/\u00df"], ["config/\u00df", "config/SS"], ["config/a", "assets/a"],
    ["config/a", "config/a"], ["config/a/b", "config/a/c", "config/a/B"], ["assets/Sprites/a.png", "assets/sprites"],
    ["config/\u00e9", "config/\u00c9"],
]


class PathTest(WriterTestCase):
    def python_verdict(self, path: str) -> bool:
        try:
            check_path(path)
        except PackageError:
            return False
        return True

    def test_a_batch_of_paths_gets_the_verdict_of_check_path(self):
        paths = [*VALID_PATHS, *INVALID_PATHS]
        reasons = self.node({"paths": paths})["paths"]
        for path, reason in zip(paths, reasons):
            self.assertEqual(reason == "", self.python_verdict(path), f"{path!r}: {reason!r}")
        for path in VALID_PATHS:
            self.assertTrue(self.python_verdict(path), path)
        for path in INVALID_PATHS:
            self.assertFalse(self.python_verdict(path), path)

    def test_a_lone_surrogate_is_no_path_because_it_has_no_utf8(self):
        self.assertNotEqual(self.node({"paths": ["config/\ud800"]})["paths"][0], "")

    def test_a_batch_of_paths_gets_the_verdict_of_check_distinct_paths(self):
        reasons = self.node({"distinct": DISTINCT_BATCHES})["distinct"]
        refused = 0
        for paths, reason in zip(DISTINCT_BATCHES, reasons):
            try:
                check_distinct_paths(paths)
                expected = True
            except PackageError:
                expected = False
            refused += not expected
            self.assertEqual(reason == "", expected, f"{paths!r}: {reason!r}")
        self.assertGreaterEqual(refused, 6)


# the manifest a case asks for, besides the files
PACKAGE_CASES = {
    "an xml file": ({"config/SceneConfig.xml": b'<?xml version="1.0"?>\n<Scene/>\n'}, {}),
    "every byte value": ({"assets/data/all.bin": every_byte_value()}, {}),
    "an empty file": ({"config/empty.txt": b""}, {}),
    "a space and a non-ASCII letter": ({"config/sub dir/caf\u00e9 menu.xml": b"<a/>"}, {}),
    "a Cyrillic folder and file": ({"assets/\u0438\u0433\u0440\u0430/\u0444\u0430\u0439\u043b.txt": b"x"}, {}),
    "commits": ({"config/a.xml": b"<a/>"}, {"commits": {"engine": "0123abc", "game": "f" * 40}}),
    "one commit": ({"config/a.xml": b"<a/>"}, {"commits": {"game": "0123abc"}}),
    "no commits": ({"config/a.xml": b"<a/>"}, {"commits": {}}),
    "a page": ({"config/a.xml": b"<a/>"}, {"page": "https://example.org/play/demo/"}),
    "a non-ASCII page": ({"config/a.xml": b"<a/>"}, {"page": "https://example.org/\u00e9/"}),
    "an empty page": ({"config/a.xml": b"<a/>"}, {"page": ""}),
    "a content version": ({"config/a.xml": b"<a/>"}, {"contentVersion": 2**31 - 1}),
    "version zero": ({"config/a.xml": b"<a/>"}, {"contentVersion": 0}),
    "no file": ({}, {}),
    "unsorted files": ({"config/z.xml": b"z", "assets/b.png": b"b", "config/a.xml": b"a", "assets/a/c.png": b"c", "assets/A.png": b"A"}, {}),
    "a quote and a backslash-free odd name": ({'config/a"b.xml': b"q", "config/a'b.xml": b"s", "config/a b .xml": b"t"}, {}),
    "astral and high BMP letters sort by code point": ({"config/\uffff.xml": b"1", "config/\U0001F600.xml": b"2", "config/z.xml": b"3"}, {}),
    "everything together": (
        {"config/SceneConfig.xml": b"<a/>", "config/caf\u00e9.xml": b"\x00\xff", "assets/sprites/a.png": every_byte_value(), "config/e.txt": b""},
        {"commits": {"engine": "abcdef0", "game": "1234567890abcdef"}, "page": "http://localhost:8080/index.html", "contentVersion": 7},
    ),
}


class PackageTest(WriterTestCase):
    def test_the_package_node_writes_is_read_back_and_equals_write_package_byte_for_byte(self):
        spec_cases = []
        for files, extra in PACKAGE_CASES.values():
            spec = {"game": GAME, "contentVersion": 1, **extra}
            spec["files"] = [{"path": path, "b64": b64(data)} for path, data in files.items()]
            spec_cases.append({"spec": spec})
        results = self.node({"packages": spec_cases})["packages"]
        for (name, (files, extra)), result in zip(PACKAGE_CASES.items(), results):
            with self.subTest(name):
                self.assertNotIn("error", result)
                zip_path = self.temp / "node" / result["zip"]
                package = read_package(zip_path)
                self.assertEqual(package.files, files)
                self.assertEqual(package.manifest.game, GAME)
                self.assertEqual(package.manifest.content_version, extra.get("contentVersion", 1))
                self.assertEqual(package.manifest.commits, extra.get("commits", {}))
                self.assertEqual(package.manifest.page, extra.get("page"))
                self.assertEqual(package.manifest.deleted, ())
                reference = self.temp / f"reference-{result['zip']}"
                write_package(reference, GAME, files, commits=extra.get("commits"), content_version=extra.get("contentVersion", 1),
                              page=extra.get("page"))
                self.assertEqual(zip_path.read_bytes(), reference.read_bytes())

    def test_the_manifest_text_is_the_one_manifest_bytes_makes(self):
        _, zip_path = self.written({"config/a.xml": b"<a/>"}, commits={"engine": "0123abc", "game": "89abcde"}, page="p")
        with zipfile.ZipFile(zip_path) as archive:
            names = archive.namelist()
            text = archive.read("manifest.json")
        self.assertEqual(names, ["manifest.json", "files/config/a.xml"])
        manifest = read_package(zip_path).manifest
        self.assertEqual(text, edits_package.manifest_bytes(manifest))
        self.assertTrue(text.endswith(b"}\n"))


class RefusalTest(WriterTestCase):
    def refused(self, files: dict[str, bytes] | list[dict], expected: str, **spec) -> None:
        spec = {"game": GAME, "contentVersion": 1, **spec}
        spec["files"] = ([{"path": path, "b64": b64(data)} for path, data in files.items()] if isinstance(files, dict) else files)
        result = self.node({"packages": [{"spec": spec}]})["packages"][0]
        self.assertIn("error", result, "a package was written")
        self.assertIn(expected, result["error"])

    def test_a_path_the_tool_refuses_is_refused_and_named(self):
        for path in ["config/a\\b", "config/a:b", "config/a.", "config/../a", "config//a", "other/a", "config/a\x01", "config"]:
            with self.subTest(path):
                self.refused({path: b"x"}, json.dumps(path)[1:-1][:8])

    def test_two_paths_that_meet_on_a_case_insensitive_disk_are_refused(self):
        self.refused({"config/a.xml": b"1", "config/A.xml": b"2"}, "the same as")
        self.refused({"config/a": b"1", "config/a/b": b"2"}, "a folder of")

    def test_a_bad_game_a_bad_version_a_bad_commit_and_a_bad_page_are_refused(self):
        files = {"config/a.xml": b"<a/>"}
        for game in ["", "a-b", "a b", "../x", "caf\u00e9", None, 5]:
            with self.subTest(game=game):
                self.refused(files, "game", game=game)
        for version in [-1, 2**31, 1.5, "1", None, "$NaN"]:
            with self.subTest(version=version):
                self.refused(files, "content version", contentVersion=version)
        for commits in [{"engine": "ABCDEF0"}, {"game": "abc"}, {"game": "g" * 7}, {"game": "a" * 65}, {"game": 5}, {"other": "0123abc"}]:
            with self.subTest(commits=commits):
                self.refused(files, "commits", commits=commits)
        for page in ["x" * 1001, "a\nb", "a\x7fb", 5]:
            with self.subTest(page=page):
                self.refused(files, "page", page=page)
        self.assertIsNotNone(self.written(files, page="x" * 1000)[1], "a page of the largest length is accepted")

    def test_the_limits_are_refused_before_a_file_is_read(self):
        too_many = [{"path": f"config/f{index}", "b64": b64(b"x")} for index in range(edits_package.MAX_FILES + 1)]
        self.refused(too_many, f"{edits_package.MAX_FILES + 1} files")
        self.refused([{"path": "config/big", "fakeLength": edits_package.MAX_FILE_BYTES + 1}], "config/big")
        near_limit = [{"path": f"config/f{index}", "fakeLength": edits_package.MAX_FILE_BYTES} for index in range(5)]
        self.refused(near_limit, "together")
        self.refused([{"path": "config/a", "b64": ""}, {"path": "config/b"}], "not bytes")

    def test_the_largest_package_count_is_accepted(self):
        files = {f"config/f{index}": b"x" for index in range(edits_package.MAX_FILES)}
        _, zip_path = self.written(files)
        self.assertEqual(len(read_package(zip_path).files), edits_package.MAX_FILES)


class RoundTripTest(WriterTestCase):
    """What the page writes is what apply_edits.py takes: an update, a new file and a file that equals the package."""

    NOTES_V1, NOTES_V2 = b"one\ntwo\n", b"one\nthree\n"

    def setUp(self):
        super().setUp()
        patcher = mock.patch.dict(os.environ, {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_SYSTEM": os.devnull})
        patcher.start()
        self.addCleanup(patcher.stop)

    def make_repository(self, name: str) -> tuple[Path, str]:
        repo = init_repository(self.temp / name)
        write_files(repo, {"CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode(), "config/notes.txt": self.NOTES_V1,
                           "config/same.txt": b"same\n", "assets/keep.bin": every_byte_value()})
        return repo, commit_all(repo, "base")

    def apply(self, zip_path: Path, repo: Path) -> tuple[int, str]:
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = apply_edits.main([str(zip_path), "--root", str(repo)])
        return code, out.getvalue() + err.getvalue()

    def page_zip(self, base: str) -> Path:
        files = {"config/notes.txt": self.NOTES_V2, "config/new/added.txt": "\u0434\u0430\n".encode(), "config/same.txt": b"same\n"}
        result, zip_path = self.written(files, commits={"game": base}, page="http://localhost/play/",
                                        contentVersion=apply_edits.engine_content_version(ENGINE_DIR))
        self.assertIsNotNone(zip_path, result)
        return zip_path

    def test_the_zip_of_the_page_is_applied_and_a_second_run_changes_nothing(self):
        repo, base = self.make_repository("repo")
        zip_path = self.page_zip(base)
        code, report = self.apply(zip_path, repo)
        self.assertEqual(code, 0, report)
        for line in ("update    config/notes.txt", "new       config/new/added.txt", "unchanged config/same.txt"):
            self.assertIn(line, report)
        self.assertEqual((repo / "config/notes.txt").read_bytes(), self.NOTES_V2)
        self.assertEqual((repo / "config/new/added.txt").read_bytes(), "\u0434\u0430\n".encode())
        self.assertEqual((repo / "assets/keep.bin").read_bytes(), every_byte_value())
        before = git_status(repo)
        code, report = self.apply(zip_path, repo)
        self.assertEqual(code, 0, report)
        self.assertEqual(git_status(repo), before)
        self.assertNotIn("update ", report)

    def test_a_file_changed_on_both_sides_refuses_the_whole_zip(self):
        repo, base = self.make_repository("clash")
        zip_path = self.page_zip(base)
        write_files(repo, {"config/notes.txt": b"one\nmine\n"})
        commit_all(repo, "the checkout moved on")
        code, report = self.apply(zip_path, repo)
        self.assertEqual(code, 1, report)
        self.assertIn("conflict  config/notes.txt", report)
        self.assertEqual((repo / "config/notes.txt").read_bytes(), b"one\nmine\n")
        self.assertFalse((repo / "config/new").exists())


def git_status(repo: Path) -> str:
    return subprocess.run(["git", "-C", str(repo), "status", "--porcelain=v1", "-uall"], capture_output=True, text=True, check=True).stdout


if __name__ == "__main__":
    unittest.main()
