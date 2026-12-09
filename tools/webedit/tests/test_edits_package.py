"""Tests of tools/webedit/edits_package.py. Run from the engine root: python3 -m unittest discover tools/webedit/tests"""

import hashlib
import stat
import struct
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

from edits_fixtures import COMMIT, GAME, info, manifest_dict, write_raw_zip, write_valid_zip

import edits_package
from edits_package import PackageError, read_package, write_package

FILES = {"config/SceneConfig.xml": b"<SceneManager/>\n", "assets/sprites/a.png": bytes(range(200))}


class TempTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.root = Path(self._temp.name)
        self.zip = self.root / "edits.zip"

    def assertRefused(self, *words: str):
        """`read_package` of self.zip raises a PackageError whose message has every word."""
        with self.assertRaises(PackageError) as context:
            read_package(self.zip)
        for word in words:
            self.assertIn(word, str(context.exception))


class RoundTripTest(TempTest):
    def test_files_deleted_and_commits_come_back(self):
        write_package(self.zip, GAME, FILES, deleted=["config/old.xml"], commits={"engine": COMMIT, "game": "89abcde"},
                      content_version=7, page="http://example/editor")
        package = read_package(self.zip)
        self.assertEqual(package.files, FILES)
        self.assertEqual(package.manifest.deleted, ("config/old.xml",))
        self.assertEqual(package.manifest.commits, {"engine": COMMIT, "game": "89abcde"})
        self.assertEqual((package.manifest.game, package.manifest.content_version, package.manifest.page), (GAME, 7, "http://example/editor"))

    def test_the_same_edits_give_the_same_bytes_in_any_order(self):
        other = self.root / "other.zip"
        write_package(self.zip, GAME, FILES, deleted=["config/b.xml", "config/a.xml"])
        write_package(other, GAME, dict(reversed(FILES.items())), deleted=["config/a.xml", "config/b.xml"])
        self.assertEqual(self.zip.read_bytes(), other.read_bytes())

    def test_the_writer_refuses_what_the_reader_refuses(self):
        with self.assertRaises(PackageError):
            write_package(self.zip, GAME, {"../x": b""})
        self.assertFalse(self.zip.exists())
        self.assertEqual([p.name for p in self.root.iterdir()], [])


class NotAPackageTest(TempTest):
    def test_a_file_that_is_not_a_zip(self):
        self.zip.write_bytes(b"this is not a zip")
        self.assertRefused("not a zip")

    def test_a_missing_file(self):
        self.assertRefused("not a zip")

    def test_a_missing_manifest(self):
        write_raw_zip(self.zip, [("files/config/a.xml", b"x")])
        self.assertRefused("manifest.json", "missing")

    def test_a_manifest_that_is_not_utf8(self):
        write_valid_zip(self.zip, {}, manifest=b"\xff\xfe{}")
        self.assertRefused("manifest.json", "UTF-8")

    def test_malformed_json(self):
        write_valid_zip(self.zip, {}, manifest=b"{not json")
        self.assertRefused("manifest.json", "JSON")

    def test_json_that_nests_too_deep(self):
        write_valid_zip(self.zip, {}, manifest=b"[" * 100000)
        self.assertRefused("manifest.json")

    def test_a_manifest_over_the_limit(self):
        write_valid_zip(self.zip, {})
        with mock.patch.object(edits_package, "MAX_MANIFEST_BYTES", 10):
            self.assertRefused("manifest.json", "larger")

    def test_a_key_given_twice(self):
        write_valid_zip(self.zip, {}, manifest=b'{"format": 1, "format": 1}')
        self.assertRefused("'format'", "twice")

    def test_a_manifest_that_is_not_an_object(self):
        write_valid_zip(self.zip, {}, manifest=b"[]")
        self.assertRefused("must be an object")


class ManifestKeysTest(TempTest):
    def refused_with(self, words, **overrides):
        write_valid_zip(self.zip, {}, **overrides)
        self.assertRefused(*words)

    def test_the_wrong_type_of_a_key(self):
        for key, value in {"game": 5, "contentVersion": "1", "files": [], "deleted": {}, "page": 1, "commits": []}.items():
            with self.subTest(key=key):
                self.refused_with([key], **{key: value})

    def test_a_bool_is_no_integer(self):
        self.refused_with(["format"], format=True)
        self.refused_with(["contentVersion"], contentVersion=True)

    def test_another_format(self):
        self.refused_with(["format", "2"], format=2)

    def test_a_bad_game(self):
        for game in ("", "a b", "../x", "game!"):
            with self.subTest(game=game):
                self.refused_with(["game"], game=game)

    def test_a_bad_commit(self):
        for commits in ({"engine": "ABC1234"}, {"engine": "abc12"}, {"engine": "g" * 8}, {"other": COMMIT}, {"game": 5}):
            with self.subTest(commits=commits):
                self.refused_with(["commits"], commits=commits)

    def test_a_missing_or_unknown_key(self):
        self.refused_with(["files", "missing"], files=None)
        self.refused_with(["unknown"], extra=1)

    def test_a_page_with_a_control_character(self):
        self.refused_with(["page"], page="a\x1b[31mred")

    def test_a_bad_entry_of_files(self):
        self.refused_with(["files.config/a.xml"], files={"config/a.xml": {"size": 1}})
        self.refused_with(["sha256"], files={"config/a.xml": {"size": 1, "sha256": "ABC"}})
        self.refused_with(["size"], files={"config/a.xml": {"size": -1, "sha256": "0" * 64}})


class PathRuleTest(TempTest):
    BAD = ["../x", "/x", "config/../x", "config//x", "config\\x", "C:/x", "config/a.", "config/a ", "config/ ", "config/./x",
           "other/x", "config", "config/", "config/a\0b", "config/a\nb", "config/a:b", "x", ""]

    def test_a_path_that_breaks_the_rule_is_refused_in_files_and_in_deleted(self):
        for path in self.BAD:
            with self.subTest(path=path, key="files"):
                write_valid_zip(self.zip, {}, files={path: {"size": 0, "sha256": hashlib.sha256(b"").hexdigest()}})
                self.assertRefused("path")
            with self.subTest(path=path, key="deleted"):
                write_valid_zip(self.zip, {}, deleted=[path])
                self.assertRefused("path")

    def test_a_path_that_is_no_text(self):
        write_valid_zip(self.zip, {}, deleted=[5])
        self.assertRefused("not a text")

    def test_a_case_folded_pair(self):
        write_valid_zip(self.zip, {}, deleted=["config/A.xml", "config/a.xml"])
        self.assertRefused("case")

    def test_a_case_folded_pair_across_files_and_deleted(self):
        write_valid_zip(self.zip, {"config/a.xml": b"x"}, deleted=["config/A.xml"])
        self.assertRefused("case")

    def test_a_path_in_files_and_in_deleted(self):
        write_valid_zip(self.zip, {"config/a.xml": b"x"}, deleted=["config/a.xml"])
        self.assertRefused("config/a.xml", "deleted")

    def test_a_file_that_is_the_folder_of_another(self):
        write_valid_zip(self.zip, {"config/a": b"x", "config/a/b": b"y"})
        self.assertRefused("folder")

    def test_dots_in_a_name_are_fine(self):
        write_package(self.zip, GAME, {"config/.hidden": b"x", "assets/a.b.c": b"y"})
        self.assertEqual(set(read_package(self.zip).files), {"config/.hidden", "assets/a.b.c"})


class EntriesTest(TempTest):
    def test_an_entry_the_manifest_does_not_list(self):
        write_valid_zip(self.zip, FILES, more_entries=[("files/config/extra.xml", b"x")])
        self.assertRefused("files/config/extra.xml", "not in the manifest")

    def test_a_manifest_file_with_no_entry(self):
        write_valid_zip(self.zip, FILES, files=manifest_dict({**FILES, "config/missing.xml": b"x"})["files"])
        self.assertRefused("config/missing.xml", "no entry")

    def test_an_entry_outside_files(self):
        write_valid_zip(self.zip, FILES, more_entries=[("other/x", b"x")])
        self.assertRefused("other/x")

    def test_an_entry_with_a_bad_path(self):
        write_valid_zip(self.zip, {}, more_entries=[("files/config/../x", b"x")])
        self.assertRefused("path")

    def test_a_duplicate_entry(self):
        write_valid_zip(self.zip, FILES, more_entries=[("files/config/SceneConfig.xml", b"<SceneManager/>\n")])
        self.assertRefused("config/SceneConfig.xml", "twice")

    def test_a_folder_entry_is_fine(self):
        write_valid_zip(self.zip, FILES, more_entries=[(info("files/config/", mode=0o040755), b""), (info("files/", mode=0o040755), b"")])
        self.assertEqual(read_package(self.zip).files, FILES)

    def test_a_folder_entry_with_dot_dot(self):
        write_valid_zip(self.zip, FILES, more_entries=[(info("files/../", mode=0o040755), b"")])
        self.assertRefused("folder")

    def test_a_symlink_entry(self):
        files = {"config/a.xml": b"../../etc/passwd"}
        write_valid_zip(self.zip, {}, manifest=manifest_dict(files), more_entries=[(info("files/config/a.xml", mode=stat.S_IFLNK | 0o777), files["config/a.xml"])])
        self.assertRefused("config/a.xml", "link")

    def test_an_unaccepted_method(self):
        write_valid_zip(self.zip, {}, manifest=manifest_dict({"config/a.xml": b"x"}),
                        more_entries=[(info("files/config/a.xml", method=zipfile.ZIP_BZIP2), b"x")])
        self.assertRefused("config/a.xml", "compression")

    def test_deflate_is_accepted(self):
        write_valid_zip(self.zip, {}, manifest=manifest_dict(FILES),
                        more_entries=[(info(f"files/{path}", method=zipfile.ZIP_DEFLATED), data) for path, data in FILES.items()])
        self.assertEqual(read_package(self.zip).files, FILES)

    def test_a_size_that_differs(self):
        files = {"config/a.xml": b"abc"}
        write_valid_zip(self.zip, files, manifest=manifest_dict({"config/a.xml": b"abcd"}))
        self.assertRefused("config/a.xml", "manifest")

    def test_a_sha256_that_differs(self):
        write_valid_zip(self.zip, {"config/a.xml": b"abc"}, manifest=manifest_dict({"config/a.xml": b"abd"}))
        self.assertRefused("config/a.xml", "sha256")


class LimitsTest(TempTest):
    def test_too_many_files(self):
        write_valid_zip(self.zip, {f"config/{n}.xml": b"x" for n in range(4)})
        with mock.patch.object(edits_package, "MAX_FILES", 3):
            self.assertRefused("files", "3")

    def test_a_file_over_the_limit(self):
        write_valid_zip(self.zip, {"config/a.xml": b"x" * 11})
        with mock.patch.object(edits_package, "MAX_FILE_BYTES", 10):
            self.assertRefused("config/a.xml", "10")

    def test_the_total_over_the_limit(self):
        write_valid_zip(self.zip, {"config/a.xml": b"x" * 6, "config/b.xml": b"y" * 6})
        with mock.patch.object(edits_package, "MAX_TOTAL_BYTES", 10):
            self.assertRefused("together")

    def test_a_header_that_lies_about_the_size_is_stopped_while_reading(self):
        # The manifest and the central directory agree on a size smaller than the data: a reader that trusted both would
        # return a cut file, and the read is limited, so the CRC of the whole data does not match
        data = b"x" * 100
        write_valid_zip(self.zip, {"config/a.xml": data}, manifest=manifest_dict({"config/a.xml": data[:10]}))
        raw = bytearray(self.zip.read_bytes())
        for signature, offset in ((b"PK\x01\x02", 24), (b"PK\x03\x04", 22)):
            position = raw.find(signature, raw.find(b"files/config/a.xml") - 100)
            while position != -1:
                if struct.unpack_from("<I", raw, position + offset)[0] == 100:
                    struct.pack_into("<I", raw, position + offset, 10)
                position = raw.find(signature, position + 1)
        self.zip.write_bytes(bytes(raw))
        self.assertRefused("config/a.xml")

    def test_an_entry_larger_than_the_manifest_says_is_refused_before_it_is_read(self):
        data = b"x" * 5000
        with mock.patch.object(edits_package, "MAX_FILE_BYTES", 100):
            write_valid_zip(self.zip, {}, manifest=manifest_dict({"config/a.xml": b"x" * 100}),
                            more_entries=[(info("files/config/a.xml", method=zipfile.ZIP_DEFLATED), data)])
            self.assertRefused("config/a.xml")


if __name__ == "__main__":
    unittest.main()
