"""The format exists twice: the reflected structs and limits in C++ and their mirror in `skeleton_xml.py`.

The writer leaves out what equals a default and refuses over a limit, so a number that drifted would write a wrong or refused file.
"""

import re
from dataclasses import MISSING, fields

import pytest

import skeleton_xml
from conftest import ENGINE_ROOT

SOURCES = ENGINE_ROOT / "src" / "Modules" / "BECore"
DATA_HEADER = (SOURCES / "Skeleton2D" / "SkeletonData.h").read_text(encoding="utf-8")
LIMITS_HEADER = (SOURCES / "Reflection" / "ReaderLimits.h").read_text(encoding="utf-8")

STRUCTS = {
    "SkeletonBone": skeleton_xml.Bone,
    "SkeletonSlot": skeleton_xml.Slot,
    "SkeletonInfluence": skeleton_xml.Influence,
    "SkeletonAttachment": skeleton_xml.Attachment,
    "SkeletonSkinEntry": skeleton_xml.SkinEntry,
    "SkeletonSkin": skeleton_xml.Skin,
    "SkeletonKey": skeleton_xml.Key,
    "SkeletonAttachmentKey": skeleton_xml.AttachmentKey,
    "SkeletonDrawOrderKey": skeleton_xml.DrawOrderKey,
    "SkeletonClipEvent": skeleton_xml.ClipEvent,
    "SkeletonBoneTimeline": skeleton_xml.BoneTimeline,
    "SkeletonSlotTimeline": skeleton_xml.SlotTimeline,
    "SkeletonClip": skeleton_xml.Clip,
    "SkeletonData": skeleton_xml.Skeleton,
}


def cpp_constants(text: str) -> dict[str, float]:
    found = re.findall(r"inline constexpr \w+ (k\w+) = ([^;]+);", text)
    return {name: eval(re.sub(r"(?<=\d)[uf]\b", "", value)) for name, value in found}  # noqa: S307 (arithmetic of the engine's header)


def mirrored_name(cpp: str) -> str:
    """`kMaxXmlDocumentBytes` -> `MAX_XML_DOCUMENT_BYTES`."""
    return re.sub(r"(?<!^)(?=[A-Z])", "_", cpp[1:]).upper()


def test_every_skeleton_limit_is_mirrored():
    block = re.search(r"namespace SkeletonLimits \{(.*?)\}  // namespace SkeletonLimits", DATA_HEADER, re.DOTALL)[1]
    limits = cpp_constants(block)
    assert limits
    for name, value in limits.items():
        assert getattr(skeleton_xml, mirrored_name(name)) == pytest.approx(value), name


@pytest.mark.parametrize("name", ["kMaxXmlDocumentBytes", "kMaxArrayElements", "kMaxPoolStringBytes"])
def test_the_reader_limits_are_mirrored(name):
    assert getattr(skeleton_xml, mirrored_name(name)) == cpp_constants(LIMITS_HEADER)[name]


def cpp_default(text: str):
    """The value a member initializer of the header stands for, in the spelling of `skeleton_xml`."""
    if "::" in text:
        return text.split("::")[1]
    if "," in text:
        return skeleton_xml.Color(*(int(part) for part in text.split(",")))
    return float(text.removesuffix("f"))


def test_the_classes_have_the_fields_and_defaults_of_the_structs():
    structs = dict(re.findall(r"^    struct (Skeleton\w+) \{\n(.*?)^    \};", DATA_HEADER, re.DOTALL | re.MULTILINE))
    assert structs.keys() == STRUCTS.keys()
    for name, body in structs.items():
        members = re.findall(r"BE_REFLECT_FIELD [\w<>]+ (\w+)(?: = ([^;]+)|\{([^}]*)\})?;", body)
        mirrored = fields(STRUCTS[name])
        assert [member[0] for member in members] == [item.name for item in mirrored], name
        for (member, assigned, braced), item in zip(members, mirrored):
            if assigned or braced:
                assert item.default == cpp_default(assigned or braced), f"{name}.{member}"
            else:  # no initializer: the empty value, which the class either has or asks the caller for
                assert item.default in ("", MISSING), f"{name}.{member}"


def test_the_enum_names_agree():
    blend_header = (SOURCES / "Renderer" / "BlendMode.h").read_text(encoding="utf-8")
    code = re.sub(r"//.*", "", DATA_HEADER + blend_header)
    declared = re.findall(r"CORE_ENUM\(\s*(\w+),\s*uint8_t,([^)]+)\)", code)
    names = {enum: tuple(re.findall(r"\w+", values)) for enum, values in declared}
    enums = skeleton_xml.ENUMS
    assert enums[(skeleton_xml.Bone, "inherit")] == names["SkeletonInherit"]
    assert enums[(skeleton_xml.Slot, "blend")] == names["BlendMode"]
    assert enums[(skeleton_xml.Attachment, "kind")] == names["SkeletonAttachmentKind"]
    assert enums[(skeleton_xml.Key, "curve")] == names["SkeletonCurve"]
