"""The parts of a glTF file (one primitive of a mesh node each) into slots and skins: what a node's `extras` say (Blender's object custom
properties), which attachment a slot shows, its bone, blend and place in the draw order. Standard library only.
"""

import math
from dataclasses import dataclass

from json_reads import Warnings, string, to_number
from skeleton_xml import Attachment, Influence, Skin, SkinEntry, SkeletonError, Slot, quote

DEFAULT_SKIN = "default"
BLEND_MODES = {"normal": "Alpha", "add": "Add", "multiply": "Multiply"}


@dataclass
class Properties:
    """What the `extras` of a mesh node say; "" and None where they say nothing."""

    slot: str = ""
    attachment: str = ""
    skin: str = ""
    sprite: str = ""
    order: float | None = None
    hidden: bool = False
    blend: str | None = None  # the engine's name


@dataclass
class Part:
    node: int
    attachment: Attachment  # its `positions`, when it has them, are in the space of `bone`
    bone: int  # the one that moves it the most
    depth: float  # mean z of its vertices at rest: the larger, the nearer to the viewer
    slot: str
    skin: str
    order: float | None
    hidden: bool
    blend: str | None


def read_properties(extras: object, where: str) -> Properties:
    if not isinstance(extras, dict):  # glTF allows any value here, and only an object can name a property
        return Properties()
    order = extras.get("order")
    if order is not None:
        order = to_number(order, f"{where} order")
        if not math.isfinite(order):
            raise SkeletonError(f"{where} order", "expected a finite number")
    hidden = extras.get("hidden", False)
    if not isinstance(hidden, (bool, int, float)) or hidden != hidden:  # the second one is a NaN
        raise SkeletonError(f"{where} hidden", "expected true, false or a number")
    blend = string(extras, "blend", "", where)
    if blend and blend not in BLEND_MODES:
        raise SkeletonError(f"{where} blend", f"{quote(blend)} is not one of {', '.join(BLEND_MODES)}")
    return Properties(
        slot=string(extras, "slot", "", where),
        attachment=string(extras, "attachment", "", where),
        skin=string(extras, "skin", "", where),
        sprite=string(extras, "sprite", "", where),
        order=order,
        hidden=bool(hidden),
        blend=BLEND_MODES.get(blend),
    )


def assemble(parts: list[Part], warnings: Warnings) -> tuple[list[Slot], list[Skin]]:
    """The slots, first behind, and the skins, the default one first; `parts` come in the order of the file's nodes."""
    skins = {DEFAULT_SKIN: Skin(DEFAULT_SKIN)}
    groups: dict[str, list[Part]] = {}  # by slot name
    for part in parts:
        skins.setdefault(part.skin, Skin(part.skin))
        groups.setdefault(part.slot, []).append(part)

    placed: list[tuple[tuple[float, float, int], Slot, list[Part]]] = []
    for name, group in groups.items():
        visible = [part for part in group if not part.hidden]
        shown = next((part for part in visible if part.skin == DEFAULT_SKIN), visible[0] if visible else None)
        lead = shown or group[0]
        order = _of_slot(name, "order", lead, group, warnings)
        blend = _of_slot(name, "blend", lead, group, warnings)
        slot = Slot(name=name, bone=lead.bone, attachment=shown.attachment.name if shown else "", blend=blend or "Alpha")
        placed.append(((order or 0.0, lead.depth, lead.node), slot, group))
    placed.sort(key=lambda each: each[0])

    for index, (_, slot, group) in enumerate(placed):
        for part in group:
            skins[part.skin].entries.append(SkinEntry(index, _in_slot(part, slot.bone)))
    return [slot for _, slot, _ in placed], list(skins.values())


def _of_slot(slot: str, property_name: str, lead: Part, group: list[Part], warnings: Warnings) -> object:
    """What the slot takes of a property each part may set: the leading part's, else the first one said; None when no part says."""
    values = [value for part in (lead, *group) if (value := getattr(part, property_name)) is not None]
    if not values:
        return None
    if any(value != values[0] for value in values):
        warnings.add(f"slot {quote(slot)}", f"its parts ask for different '{property_name}', the one of the setup attachment wins")
    return values[0]


def _in_slot(part: Part, bone: int) -> Attachment:
    """Unweighted vertices are read in the slot bone's space: a part of another bone is given one influence a vertex instead."""
    attachment = part.attachment
    if attachment.positions and part.bone != bone:
        points = zip(attachment.positions[::2], attachment.positions[1::2])
        attachment.influences = [Influence(part.bone, x, y, 1.0) for x, y in points]
        attachment.influenceCounts = [1] * len(attachment.influences)
        attachment.positions = []
    return attachment
