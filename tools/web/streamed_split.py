"""Publishes the `streamed/` folders of a web build beside its page. cmake/BagiWeb.cmake runs it at build time; standard library only.

    python tools/web/streamed_split.py --out <bin>/<App>.streamed \\
        --split /bagi/app config <preloaded folder> <XML folder> --keep /bagi/web config <folder> --exclude "*.slang"

A `--split` folder (config/ or assets/ of the engine or the app, lowest layer first) is preloaded without its `streamed/`, whose files
are copied into <out>/<layer>/ and listed in <out>/index.xml. A `--keep` folder (a web overlay, above every --split one) is preloaded
whole. The XML folder is what a cooked config/ was made from: a `.bin` names no other file, so the references are read there.
The index is described in tools/web/CLAUDE.md. It is read with patterns, not `xml.etree`: a Homebrew Python can lack pyexpat.
"""

from __future__ import annotations

import argparse
import fnmatch
import html
import re
import shutil
import sys
from dataclasses import dataclass
from pathlib import Path
from urllib.parse import quote

INDEX_NAME = "index.xml"
# What the folder is called beside the page, and so the first part of every url
PUBLISHED_FOLDER = "streamed"
# The folder of a content root's config/ and assets/ that a page does not preload
STREAMED_FOLDER = "streamed"
CONFIG_FOLDER = "config"
SCENE_FILE = "SceneConfig.xml"
XML_SUFFIX = ".xml"
BINARY_SUFFIX = ".bin"
NODE_TAG = b"node"

_MARKUP = re.compile(
    rb"""(?P<comment><!--.*?-->|<!\[CDATA\[.*?\]\]>|<\?.*?\?>|<!DOCTYPE[^<>]*>)
       | <(?P<tag>[^\s/<>!?"'=]+)(?P<attributes>(?:"[^"]*"|'[^']*'|[^"'<>])*)>
    """, re.DOTALL | re.VERBOSE)
_REF_ATTRIBUTE = re.compile(rb"""(?<![^\s])ref\s*=\s*(?:"(?P<double>[^"]*)"|'(?P<single>[^']*)')""")
# A value or a text that starts a path below assets/streamed/
_STREAMED_ASSET = re.compile(rb"""["'>]\s*(?P<path>assets/streamed/[^"'<]*)""")
# The names a node reference may have (IsValidNodeRef of BECore/Scene/SceneNodeFiles.cpp)
_NODE_REF = re.compile(r"[A-Za-z0-9_-]+(?:/[A-Za-z0-9_-]+)*")


class SplitError(Exception):
    """The page cannot be published as it is; the message names the file and what it asks for."""


@dataclass(frozen=True)
class Folder:
    root: str  # the virtual root of the layer: /bagi/app
    name: str  # config or assets
    shipped: Path  # what the page preloads
    source: Path  # the XML of a config/ folder
    split: bool


@dataclass(frozen=True)
class NodeFile:
    path: str  # the virtual path of the shipped file
    xml: Path | None  # None when only a .bin is there


def _excluded(path: Path, patterns: list[str]) -> bool:
    # The whole path, as emcc's file packager matches --exclude-file
    return any(fnmatch.fnmatch(str(path), pattern) for pattern in patterns)


def published_files(folders: list[Folder], excludes: list[str]) -> dict[str, tuple[Folder, Path]]:
    """virtual path -> (folder, file) of every file below a streamed/ that the page does not preload: the highest layer that has the
    path wins, and one a --keep folder has is in the package already. Hidden files are left out."""
    winners: dict[str, tuple[Folder, Path]] = {}
    for folder in folders:
        for file in sorted((folder.shipped / STREAMED_FOLDER).rglob("*")):
            relative = file.relative_to(folder.shipped)
            if not file.is_file() or any(part.startswith(".") for part in relative.parts) or _excluded(file, excludes):
                continue
            winners[f"{folder.name}/{relative.as_posix()}"] = (folder, file)
    return {path: winner for path, winner in winners.items() if winner[0].split}


def node_files(folders: list[Folder]) -> dict[str, NodeFile]:
    """reference -> the file a page reads for it, of every file of a config/ folder that could be a node file."""
    found: dict[str, NodeFile] = {}
    for folder in folders:
        if folder.name != CONFIG_FOLDER:
            continue
        for file in sorted(folder.shipped.rglob("*")):
            if file.suffix not in (XML_SUFFIX, BINARY_SUFFIX) or not file.is_file():
                continue
            relative = file.relative_to(folder.shipped)
            ref = relative.with_suffix("").as_posix()
            if not _NODE_REF.fullmatch(ref):
                continue
            xml = file if file.suffix == XML_SUFFIX else folder.source / relative.with_suffix(XML_SUFFIX)
            found[ref] = NodeFile(f"{folder.name}/{relative.as_posix()}", xml if xml.is_file() else None)
    return found


def node_references(data: bytes) -> list[str]:
    """The references of the `<node ref>` elements of a document, commented-out ones left out."""
    references = []
    for match in _MARKUP.finditer(data):
        if match["tag"] != NODE_TAG:
            continue
        ref = _REF_ATTRIBUTE.search(match["attributes"])
        if ref:
            value = ref["double"] if ref["double"] is not None else ref["single"]
            references.append(html.unescape(value.decode("utf-8", "replace")))
    return references


def streamed_assets(data: bytes) -> list[str]:
    """The paths below assets/streamed/ that a document names outside its comments."""
    text = _MARKUP.sub(lambda match: b"" if match["comment"] else match[0], data)
    return [match["path"].decode("utf-8", "replace") for match in _STREAMED_ASSET.finditer(text)]


def needed_files(ref: str, nodes: dict[str, NodeFile], published: dict, visited: set[str] | None = None) -> set[str]:
    """The published files the node file `ref` needs as node files: its own and what it nests, at any depth."""
    visited = set() if visited is None else visited
    node = nodes.get(ref)
    if node is None or ref in visited:
        return set()
    visited.add(ref)
    needed = {node.path} if node.path in published else set()
    if node.xml is not None:
        for nested in node_references(node.xml.read_bytes()):
            needed |= needed_files(nested, nodes, published, visited)
    return needed


def check_scene(folders: list[Folder], nodes: dict[str, NodeFile], published: dict) -> None:
    """SplitError when the scene config the page reads, or a node file it brings, asks for what is not in the package."""
    scenes = [file for folder in folders if folder.name == CONFIG_FOLDER
              for file in [folder.shipped / SCENE_FILE if (folder.shipped / SCENE_FILE).is_file() else folder.source / SCENE_FILE]
              if file.is_file()]
    if not scenes:
        return
    problems = []
    visited: set[str] = set()
    pending = [scenes[-1]]
    while pending:
        file = pending.pop(0)
        data = file.read_bytes()
        problems += [f"{file} names \"{path}\"" for path in streamed_assets(data)]
        for ref in node_references(data):
            if ref.startswith(f"{STREAMED_FOLDER}/"):
                problems.append(f"{file} names <node ref=\"{ref}\">")
                continue
            node = nodes.get(ref)
            if node is None or ref in visited:
                continue
            visited.add(ref)
            if node.path in published:
                problems.append(f"{file} names <node ref=\"{ref}\">, a streamed file")
            elif node.xml is not None:
                pending.append(node.xml)
    if problems:
        raise SplitError("\n".join(problems) + "\nThe page has no streamed file when the scene loads: move what the scene names out of "
                         "streamed/, or leave it to a piece of a WorldStreamingComponent")


def index_text(published: dict[str, tuple[Folder, Path]], nodes: dict[str, NodeFile]) -> str:
    lines = ['<?xml version="1.0" encoding="utf-8"?>', "<streamed>"]
    for path in sorted(published):
        folder, file = published[path]
        url = f"{PUBLISHED_FOLDER}/{quote(f'{layer_of(folder)}/{path}')}"
        lines.append(f'  <file path="{html.escape(path)}" root="{html.escape(folder.root)}" url="{html.escape(url)}" '
                     f'size="{file.stat().st_size}"/>')
    for ref in sorted(nodes):
        needed = needed_files(ref, nodes, published)
        if not needed:
            continue
        lines.append(f'  <node ref="{html.escape(ref)}">')
        lines += [f'    <file path="{html.escape(path)}"/>' for path in sorted(needed)]
        lines.append("  </node>")
    lines.append("</streamed>")
    return "\n".join(lines) + "\n"


def layer_of(folder: Folder) -> str:
    """The folder of the published files of a layer: the last part of its virtual root."""
    return folder.root.rsplit("/", 1)[-1]


def split(folders: list[Folder], out: Path, excludes: list[str]) -> int:
    """Writes `out` anew with the published files and the index, and returns their number. SplitError, and `out` left without an
    index, when the scene asks for one of them."""
    published = published_files(folders, excludes)
    nodes = node_files(folders)
    if out.exists():
        shutil.rmtree(out)
    check_scene(folders, nodes, published)
    out.mkdir(parents=True)
    for path, (folder, file) in published.items():
        target = out / layer_of(folder) / path
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(file, target)
    (out / INDEX_NAME).write_text(index_text(published, nodes), encoding="utf-8")
    return len(published)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Publish the streamed/ folders of a web build beside its page.")
    parser.add_argument("--out", type=Path, required=True, help="the folder to write, <bin>/<App>.streamed: emptied first")
    parser.add_argument("--split", nargs=4, action="append", default=[], metavar=("ROOT", "FOLDER", "DIR", "XML_DIR"),
                        help="a preloaded config/ or assets/ folder whose streamed/ is published; repeatable, lowest layer first")
    parser.add_argument("--keep", nargs=3, action="append", default=[], metavar=("ROOT", "FOLDER", "DIR"),
                        help="a folder preloaded whole, above every --split one; repeatable")
    parser.add_argument("--exclude", action="append", default=[], metavar="PATTERN", help="an --exclude-file pattern of the package")
    args = parser.parse_args(argv)
    folders = [Folder(root, name, Path(shipped), Path(source), True) for root, name, shipped, source in args.split]
    folders += [Folder(root, name, Path(shipped), Path(shipped), False) for root, name, shipped in args.keep]
    try:
        count = split(folders, args.out, args.exclude)
    except (SplitError, OSError) as error:
        print(f"streamed_split.py: {error}", file=sys.stderr)
        return 1
    print(f"streamed_split.py: {count} files published in {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
