#!/usr/bin/env python3
"""Converts a Spine JSON export into the engine's `*.skeleton.xml` (tools/skeleton/CLAUDE.md).

    python3 tools/skeleton/spine_import.py hero.json -o config/skeletons/hero.skeleton.xml

Written from the public description of the JSON export format only. Spine is +Y up with counter-clockwise degrees, the engine +Y down with
clockwise degrees, so every point is `(x, -y)` and every angle is negated; lengths, sizes and scales stay. What the engine's format cannot
hold is a `warning:` line, what cannot be read is one `error:` line and no file. Standard library only, Python 3.10+.
"""

import argparse
import json
import math
import os
import re
import sys
from pathlib import Path

from skeleton_xml import MAX_INFLUENCES, Attachment, Bone, Influence, Skeleton, SkeletonError, Skin, SkinEntry, Slot, quote, render
from spine_clips import ClipConverter
from spine_json import Warnings, array, as_object, color, member, number, numbers, required, string, to_number, whole

SUFFIX = ".skeleton.xml"

OLDEST_VERSION = (3, 8)
NEWEST_VERSION = (4, 2)

EXIT_OK = 0
EXIT_REFUSED = 1
EXIT_USAGE = 2

# Spine's transform mode to the engine's, and whether Spine also drops a reflection that the engine's mode keeps
INHERIT_MODES = {
    "normal": ("Normal", False),
    "onlyTranslation": ("OnlyTranslation", False),
    "noRotationOrReflection": ("NoRotation", True),
    "noScale": ("NoScale", False),
    "noScaleOrReflection": ("NoScale", True),
}
BLEND_MODES = {"normal": "Alpha", "additive": "Add", "multiply": "Multiply", "screen": "Alpha"}

CONSTRAINT_KEYS = ("ik", "transform", "path", "physics", "constraints")
TOP_KEYS = frozenset(("skeleton", "bones", "slots", "skins", "events", "animations", *CONSTRAINT_KEYS))
DEFAULT_SKIN = "default"


class Converter:
    def __init__(self, export: dict, sprite_prefix: str, warnings: Warnings):
        self._export = export
        self._sprite_prefix = sprite_prefix
        self._warnings = warnings
        self._bones: dict[str, int] = {}
        self._bone_count = 0
        self._slots: dict[str, int] = {}
        self._skin_attachments: dict[str, dict] = {}  # by skin name, as exported: where a linked mesh finds its parent

    def convert(self, name: str) -> Skeleton:
        legacy = self._check_version()
        self._check_top_keys()
        bones, slots, skins = self._convert_bones(), self._convert_slots(), self._convert_skins()
        clips = ClipConverter(self._export, legacy, self._bones, slots, self._warnings).convert()
        return Skeleton(name=name, bones=bones, slots=slots, skins=skins, clips=clips)

    def _check_version(self) -> bool:
        """True for a 3.8 export, whose animations are spelled differently."""
        text = string(member(self._export, "skeleton", "export"), "spine", "", "skeleton")
        found = re.match(r"(\d+)\.(\d+)", text)
        if not found:
            self._warnings.add("skeleton", f"no readable Spine version, read as {NEWEST_VERSION[0]}.x")
            return False
        version = (int(found[1]), int(found[2]))
        if version < OLDEST_VERSION:
            raise SkeletonError("skeleton", f"exported by Spine {quote(text)}; export with {OLDEST_VERSION[0]}.{OLDEST_VERSION[1]} or later")
        if version > NEWEST_VERSION:
            self._warnings.add("skeleton", f"Spine {quote(text)} is newer than {NEWEST_VERSION[0]}.{NEWEST_VERSION[1]}, read as {NEWEST_VERSION[0]}.x")
        return version < (4, 0)

    def _check_top_keys(self) -> None:
        for key, value in self._export.items():
            if key in CONSTRAINT_KEYS:
                if value:
                    self._warnings.add(key, "constraints are not supported, the bones keep their own values")
            elif key not in TOP_KEYS:
                self._warnings.add(quote(key), "an unknown part of the export, ignored")

    def _convert_bones(self) -> list[Bone]:
        if "bones" not in self._export:
            raise SkeletonError("bones", "the export has no bones (not a Spine JSON export?)")
        bones: list[Bone] = []
        mirrored: list[bool] = []  # the bone or one above it has a negative scale
        for index, value in enumerate(array(self._export, "bones", "export")):
            data = as_object(value, f"bones[{index}]")
            name = required(data, "name", f"bones[{index}]")
            where = f"bone {quote(name)}"
            parent_name = string(data, "parent", "", where)
            parent = self._bones.get(parent_name, -1)
            if parent_name and parent < 0:
                raise SkeletonError(where, f"the parent {quote(parent_name)} is not a bone before it")
            bone = Bone(
                name=name,
                parent=parent,
                length=number(data, "length", 0.0, where),
                x=number(data, "x", 0.0, where),
                y=-number(data, "y", 0.0, where),
                rotation=-number(data, "rotation", 0.0, where),
                scaleX=number(data, "scaleX", 1.0, where),
                scaleY=number(data, "scaleY", 1.0, where),
                shearX=-number(data, "shearX", 0.0, where),
                shearY=-number(data, "shearY", 0.0, where),
                inherit=self._inherit(data, parent >= 0 and mirrored[parent], where),
            )
            if data.get("skin"):
                self._warnings.add(where, "is active only with its skin in Spine, the engine keeps it always active")
            mirrored.append(bone.scaleX < 0.0 or bone.scaleY < 0.0 or (parent >= 0 and mirrored[parent]))
            self._bones[name] = len(bones)
            bones.append(bone)
        self._bone_count = len(bones)
        return bones

    def _inherit(self, data: dict, under_mirror: bool, where: str) -> str:
        key = "inherit" if "inherit" in data else "transform"  # 4.2 renamed it
        text = string(data, key, "normal", where)
        if text not in INHERIT_MODES:
            raise SkeletonError(where, f"unknown transform mode {quote(text)}")
        mode, drops_reflection = INHERIT_MODES[text]
        if drops_reflection and under_mirror:
            self._warnings.add(where, f"'{text}' under a negative scale: the engine's {mode} keeps the reflection of the bones above")
        return mode

    def _convert_slots(self) -> list[Slot]:
        slots: list[Slot] = []
        for index, value in enumerate(array(self._export, "slots", "export")):
            data = as_object(value, f"slots[{index}]")
            name = required(data, "name", f"slots[{index}]")
            where = f"slot {quote(name)}"
            bone = required(data, "bone", where)
            if bone not in self._bones:
                raise SkeletonError(where, f"there is no bone {quote(bone)}")
            blend = string(data, "blend", "normal", where)
            if blend not in BLEND_MODES:
                raise SkeletonError(where, f"unknown blend mode {quote(blend)}")
            if blend == "screen":
                self._warnings.add(where, "the screen blend is not supported, drawn with the normal one")
            if "dark" in data:
                self._warnings.add(where, "the two-colour tint ('dark') is not supported")
            self._slots[name] = len(slots)
            slots.append(Slot(name=name, bone=self._bones[bone], color=color(data, "color", where), attachment=string(data, "attachment", "", where), blend=BLEND_MODES[blend]))
        return slots

    def _convert_skins(self) -> list[Skin]:
        exported: list[tuple[str, dict]] = []
        for index, value in enumerate(array(self._export, "skins", "export")):
            data = as_object(value, f"skins[{index}]")
            name = required(data, "name", f"skins[{index}]")
            self._skin_attachments[name] = member(data, "attachments", f"skin {quote(name)}")
            exported.append((name, data))
        skins = [self._convert_skin(name, data) for name, data in exported]
        # The default skin is the one every slot falls back to: the engine takes skin 0
        default = next((index for index, skin in enumerate(skins) if skin.name == DEFAULT_SKIN), None)
        skins.insert(0, Skin(DEFAULT_SKIN) if default is None else skins.pop(default))
        return skins

    def _convert_skin(self, name: str, data: dict) -> Skin:
        where = f"skin {quote(name)}"
        for key in CONSTRAINT_KEYS:
            if data.get(key):
                self._warnings.add(where, f"its '{key}' constraints are not supported")
        skin = Skin(name)
        for slot_name, attachments in self._skin_attachments[name].items():
            if slot_name not in self._slots:
                raise SkeletonError(where, f"there is no slot {quote(slot_name)}")
            place = f"{where} slot {quote(slot_name)}"
            for key, value in as_object(attachments, place).items():
                attachment_place = f"{place} attachment {quote(key)}"
                attachment = self._convert_attachment(key, as_object(value, attachment_place), slot_name, attachment_place)
                if attachment is not None:
                    skin.entries.append(SkinEntry(self._slots[slot_name], attachment))
        return skin

    def _convert_attachment(self, key: str, data: dict, slot_name: str, where: str) -> Attachment | None:
        """The attachment the engine knows by the placeholder `key`, or None for a kind it does not have."""
        kind = string(data, "type", "region", where)
        if kind not in ("region", "mesh", "linkedmesh"):
            self._warnings.add(where, f"an attachment of the type {quote(kind)} is not supported, skipped")
            return None
        if "sequence" in data:
            self._warnings.add(where, "a sequence is not supported, the sprite is the name without a frame number")
        if kind == "region":
            return self._convert_region(key, data, where)
        return self._convert_mesh(key, data, slot_name, where)

    def _sprite(self, key: str, data: dict, where: str) -> str:
        """`path`, else the attachment's own `name`, else the placeholder: the name of the image."""
        return self._sprite_prefix + (string(data, "path", "", where) or string(data, "name", "", where) or key)

    def _convert_region(self, key: str, data: dict, where: str) -> Attachment:
        if "width" not in data or "height" not in data:
            raise SkeletonError(where, "a region without 'width' and 'height'")
        return Attachment(
            name=key,
            sprite=self._sprite(key, data, where),
            color=color(data, "color", where),
            x=number(data, "x", 0.0, where),
            y=-number(data, "y", 0.0, where),
            rotation=-number(data, "rotation", 0.0, where),
            scaleX=number(data, "scaleX", 1.0, where),
            scaleY=number(data, "scaleY", 1.0, where),
            width=number(data, "width", 0.0, where),
            height=number(data, "height", 0.0, where),
        )

    def _convert_mesh(self, key: str, data: dict, slot_name: str, where: str) -> Attachment:
        mesh = Attachment(name=key, kind="Mesh", sprite=self._sprite(key, data, where), color=color(data, "color", where))
        self._read_geometry(mesh, *self._geometry_source(data, slot_name, where))
        return mesh

    def _geometry_source(self, data: dict, slot_name: str, where: str) -> tuple[dict, str]:
        """The mesh that holds the vertices of `data` and its place: itself, or the end of its chain of links."""
        visited: set[tuple[str, str]] = set()
        while string(data, "type", "region", where) == "linkedmesh":
            skin_name = string(data, "skin", DEFAULT_SKIN, where)
            parent = required(data, "parent", where)
            if (skin_name, parent) in visited:
                raise SkeletonError(where, "the linked meshes form a cycle")
            visited.add((skin_name, parent))
            attachments = member(self._skin_attachments.get(skin_name, {}), slot_name, f"skin {quote(skin_name)} slot")
            if parent not in attachments:
                raise SkeletonError(where, f"there is no parent mesh {quote(parent)} in this slot of the skin {quote(skin_name)}")
            where = f"skin {quote(skin_name)} slot {quote(slot_name)} attachment {quote(parent)}"
            data = as_object(attachments[parent], where)
        if string(data, "type", "region", where) != "mesh":
            raise SkeletonError(where, "the parent of a linked mesh is not a mesh")
        return data, where

    def _read_geometry(self, mesh: Attachment, data: dict, where: str) -> None:
        mesh.uvs = numbers(data, "uvs", where)  # both are v down over the image: not reflected
        mesh.triangles = [whole(value, f"{where} triangles") for value in array(data, "triangles", where)]
        vertices = numbers(data, "vertices", where)
        if len(mesh.uvs) % 2 or len(vertices) < len(mesh.uvs):
            raise SkeletonError(where, f"{len(vertices)} vertex numbers do not fit {len(mesh.uvs)} uv numbers")
        # The export marks a weighted mesh only by having more numbers than uvs
        if len(vertices) == len(mesh.uvs):
            mesh.positions = [-value if at % 2 else value for at, value in enumerate(vertices)]
        else:
            self._read_weights(mesh, vertices, where)

    def _read_weights(self, mesh: Attachment, vertices: list[float], where: str) -> None:
        """Per vertex the number of bones, then `(bone, x, y, weight)` for each of them."""
        at = 0
        for vertex in range(len(mesh.uvs) // 2):
            count = whole(vertices[at], f"{where} vertex {vertex}") if at < len(vertices) else 0
            end = at + 1 + 4 * count
            if count < 1 or end > len(vertices):
                raise SkeletonError(where, f"the weighted vertices end early or have no bone at vertex {vertex}")
            influences: list[Influence] = []
            for start in range(at + 1, end, 4):
                bone, x, y, weight = vertices[start : start + 4]
                index = whole(bone, f"{where} vertex {vertex}")
                if not 0 <= index < self._bone_count:
                    raise SkeletonError(where, f"vertex {vertex} names the bone {index}, which does not exist")
                if not (math.isfinite(weight) and weight >= 0.0):
                    raise SkeletonError(where, f"vertex {vertex} has a weight that is not a positive number")
                if weight > 0.0:
                    influences.append(Influence(index, x, -y, weight))
            at = end
            if not influences:
                raise SkeletonError(where, f"vertex {vertex} has no weight")
            if len(influences) > MAX_INFLUENCES:
                self._warnings.add(where, f"more than {MAX_INFLUENCES} bones move a vertex, the {MAX_INFLUENCES} largest weights are kept")
                heaviest = sorted(range(len(influences)), key=lambda index: -influences[index].weight)[:MAX_INFLUENCES]
                influences = [influences[index] for index in sorted(heaviest)]
            total = sum(influence.weight for influence in influences)
            for influence in influences:
                influence.weight /= total
            mesh.influenceCounts.append(len(influences))
            mesh.influences.extend(influences)
        if at != len(vertices):
            raise SkeletonError(where, f"{len(vertices) - at} numbers are left after the last weighted vertex")


def read_export(source: bytes) -> dict:
    try:
        export = json.loads(source.decode("utf-8-sig"))
    except (UnicodeDecodeError, ValueError, RecursionError) as error:
        raise SkeletonError("export", f"not a JSON export: {error}") from None
    return as_object(export, "export")


def sprite_names(skeleton: Skeleton) -> list[str]:
    """Every sprite the skeleton draws, once, in the order of the file."""
    return list(dict.fromkeys(entry.attachment.sprite for skin in skeleton.skins for entry in skin.entries))


def _parse_arguments(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Converts a Spine JSON export into the engine's skeleton file.")
    parser.add_argument("export", type=Path, help="the Spine JSON export")
    parser.add_argument("-o", "--output", type=Path, required=True, metavar=f"NAME{SUFFIX}", help="the file to write; NAME is the skeleton's name")
    parser.add_argument("--sprite-prefix", default="", metavar="TEXT", help="put before every sprite name")
    parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when the file differs from the conversion")
    arguments = parser.parse_args(argv)
    if not arguments.output.name.endswith(SUFFIX) or arguments.output.name == SUFFIX:
        parser.error(f"the output is named NAME{SUFFIX}")
    return arguments


def main(argv: list[str] | None = None) -> int:
    arguments = _parse_arguments(argv)
    try:
        source = arguments.export.read_bytes()
    except OSError as error:
        print(f"error: {arguments.export}: cannot read: {error.strerror}", file=sys.stderr)
        return EXIT_USAGE

    warnings = Warnings()
    failure = None
    try:
        converter = Converter(read_export(source), arguments.sprite_prefix, warnings)
        skeleton = converter.convert(arguments.output.name.removesuffix(SUFFIX))
        data = render(skeleton)
    except SkeletonError as error:
        failure = error
    for line in warnings.lines():
        print(line, file=sys.stderr)
    if failure is not None:
        print(f"error: {failure.where}: {failure.what}", file=sys.stderr)
        return EXIT_REFUSED

    try:
        if arguments.check:
            if not arguments.output.is_file() or arguments.output.read_bytes() != data:
                print(f"error: {arguments.output}: differs from the conversion of {arguments.export}", file=sys.stderr)
                return EXIT_REFUSED
        else:
            temporary = arguments.output.with_name(arguments.output.name + ".tmp")
            temporary.write_bytes(data)
            os.replace(temporary, arguments.output)
    except OSError as error:
        print(f"error: {arguments.output}: {error.strerror}", file=sys.stderr)
        return EXIT_USAGE
    for sprite in sprite_names(skeleton):
        print(sprite)
    return EXIT_OK


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):  # a name of the export must print on any console
        stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    sys.exit(main())
