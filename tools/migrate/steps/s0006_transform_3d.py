"""Step 6 to 7: the TransformComponent of a scene node places it in the space of its parent, with a quaternion as its rotation; the size and
the pivot of its box are the RectComponent's alone.

    <component type="TransformComponent" x="10" y="20" width="64" height="32" pivotX="0"/>
becomes
    <component type="TransformComponent" x="10" y="20"/>
    <component type="RectComponent" width="64" height="32" pivotX="0"/>

It matches a TransformComponent in the `components` of a `node` (an inline node, a node of `<children>`, a node file, an override of a `<node ref>`).
A `<node ref>` inside `<children>` is no reference to the engine, which expands none there: it loads as an inline node of what is written, and its node file plays no part. It is
converted by the rules of a node, with what is below it, and noted, since an instance was probably meant. Every rule below about a `<node ref>` is about the others.

- A node: `width`, `height`, `pivotX` and `pivotY` move into a RectComponent added after the transform, also when none of them is written: a transform without them was a box of 1 by 1
  about its centre, which is what an empty RectComponent says, and an override of a reference needs the component to be in the node file. A node that already has a RectComponent keeps
  it: the engine read its values, so the four attributes of the transform are dropped.
- An override of a `<node ref>`: the attributes move into a RectComponent entry added after the transform entry, and a transform entry with nothing left is dropped. An override that
  already has a RectComponent entry overrides a node file that holds one (an entry for a component the file lacks drops the reference), so the engine read the rect and the transform's
  four attributes of the override are dropped. Without such an entry the step cannot see whether the node file held a RectComponent at version 6 (it reads one file); if it did, the
  engine ignored these attributes until now, so every such override is noted to be checked.

Then the position and the turn of every node become relative to the nearest node above it that has a TransformComponent (one without passes
through), since a child follows that node now. At version 6 they were numbers of the scene; the new ones give the same box there, computed
top down from the old ones:

- Under an unturned node: x and y less those of that node, in decimal. An axis the node above does not move is left as written.
- Under a turned node: x and y are taken back through the turn about its pivot, for the pivot of the child's own box, and the rotation is the
  difference of the two.

Every such node is noted, changed or not: code that wrote scene numbers into it writes numbers of the parent now. An override of a
`<node ref>` that sets the position, the turn, the size or the pivot is noted too: the nodes below the instance's root follow it now, and the
step reads one file, so it cannot tell whether the node file has any.

Last, the attribute `rotation`, degrees about the Z axis (clockwise on the screen), becomes the child element of the quaternion:

    <component type="TransformComponent" rotation="90"/>
becomes
    <component type="TransformComponent">
      <rotation x="0" y="0" z="0.70710677" w="0.70710677"/>
    </component>

Each number is the shortest text that reads back as the same single precision value; what is nearer to zero than the sine and cosine of a double can say is 0. A rotation of 0 is
dropped from a node, where it is the default; in an override it replaces the rotation of the node file, so it is written as the element of no turn.

Refused: a rotation that is no finite number, and a value the relative position needs that is none.

A relative position cannot be told from a scene one, so unlike the other steps this one must not meet its own output: the version stamp
holds that.
"""

import math
import struct
from decimal import Decimal, InvalidOperation

from migrate import step
from xmltext import escape_attribute

TRANSFORM = "TransformComponent"
RECT = "RectComponent"
PLACE_FIELDS = ("x", "y", "rotation")
RECT_FIELDS = ("width", "height", "pivotX", "pivotY")
# What a field left out reads as
DEFAULTS = {"x": "0", "y": "0", "rotation": "0", "width": "1", "height": "1", "pivotX": "0.5", "pivotY": "0.5"}
# A position computed through a turn that is nearer to zero than this is the sine and cosine's own error
ZERO_BELOW = 1e-6
# The same for a component of a quaternion, computed straight from the angle: a real turn of a millionth of a degree is far above it
QUATERNION_ZERO_BELOW = 1e-12
NO_TURN = '<rotation x="0" y="0" z="0" w="1"/>'
# The largest finite single precision value: what is past it, the engine cannot read as a number
FLOAT32_MAX = 3.4028234663852886e38
# Enough significant digits to name any single precision value
FLOAT32_DIGITS = 9


def _is_components_of_a_node(element) -> bool:
    return element.name == "components" and element.parent is not None and element.parent.name == "node"


def _components_of_type(components, kind: str) -> list:
    return [c for c in components.elements if c.name == "component" and c.get("type") == kind]


def _add_rect_after(components, transform, fields):
    attributes = "".join(f' {name}="{escape_attribute(value)}"' for name, value in fields)
    # The new element closes as the transform does, `/>` or ` />`
    tail = " " if transform.tail == " " else ""
    return components.add_child(f'<component type="{RECT}"{attributes}{tail}/>', components.elements.index(transform) + 1)


def _drop_fields(transform, fields) -> None:
    for name, _ in fields:
        transform.remove(name)


def _move_in_a_node(components, transform, fields, ctx) -> None:
    names = ", ".join(name for name, _ in fields)
    if _components_of_type(components, RECT):
        if fields:
            ctx.report(transform, f"{TRANSFORM}: removed {names}, which the engine ignored beside the {RECT}")
    else:
        _add_rect_after(components, transform, fields)
        what = f"{names} moved into a new {RECT}" if fields else f"a {RECT} of the default box added"
        ctx.report(transform, f"{TRANSFORM}: {what}")
    _drop_fields(transform, fields)


def _move_in_an_override(components, transform, fields, ctx) -> None:
    if not fields:
        return
    names = ", ".join(name for name, _ in fields)
    if _components_of_type(components, RECT):
        ctx.report(transform, f"{TRANSFORM}: removed {names} of the override, which the engine ignored: the node file holds a {RECT}. Set them on the {RECT} entry if they were meant")
    else:
        _add_rect_after(components, transform, fields)
        ctx.report(transform, f"{TRANSFORM}: {names} moved into a new {RECT} entry of the override. If the node file already held a {RECT}, the engine ignored them until now: check the instance")
    _drop_fields(transform, fields)
    if transform.attribute_names() == ["type"] and not transform.elements:
        components.remove_child(transform)


def _is_instance(node) -> bool:
    """A `<node ref>` the engine expands: one inside `<children>` loads as an inline node of what is written."""
    return node.has("ref") and (node.parent is None or node.parent.name != "children")


def _entries(node, kind: str) -> list:
    components = node.child("components")
    return _components_of_type(components, kind) if components is not None else []


class _Box:
    """The box a node had at version 6, as written: taken before the node is converted, for it and for the nodes below it."""

    def __init__(self, transform, rect) -> None:
        self.transform = transform
        self._written = {}
        for element, names in ((transform, PLACE_FIELDS), (rect, RECT_FIELDS)):
            if element is not None:
                self._written.update({name: (element, value) for name, value in element.items() if name in names})

    def number(self, name: str, ctx) -> Decimal:
        """The value of `name`, its default when left out; InvalidOperation after a refusal of what is no finite number."""
        element, text = self._written.get(name, (self.transform, DEFAULTS[name]))
        try:
            value = Decimal(text.strip())
        except InvalidOperation:
            value = None
        if value is None or not value.is_finite():
            ctx.fail(element, f'{element.get("type")}: {name}="{text}" is not a number, so the position of a nested node cannot be computed')
            raise InvalidOperation
        return value

    def pivot_point(self, ctx) -> tuple:
        """The pivot of the turn in box space."""
        width, height, pivot_x, pivot_y = (float(self.number(name, ctx)) for name in RECT_FIELDS)
        return width * pivot_x, height * pivot_y


def _decimal_text(value: Decimal) -> str:
    text = format(value.normalize(), "f")
    return "0" if text == "-0" else text


def _float32(value: float) -> float:
    return struct.unpack("f", struct.pack("f", value))[0]


def _computed_text(value: float, zero_below: float = ZERO_BELOW) -> str:
    """The shortest text that the engine reads as the same float as `value`."""
    if abs(value) < zero_below:
        return "0"
    for digits in range(1, FLOAT32_DIGITS + 1):
        text = f"{value:.{digits}g}"
        if _float32(float(text)) == _float32(value):
            break
    return _decimal_text(Decimal(text))


def _relative_values(box: _Box, above: _Box, ctx) -> list:
    """(name, text) of every field of `box` that has to change to stand where it did, now that it is measured from `above`."""
    turn = above.number("rotation", ctx)
    if turn == 0:
        offsets = [(axis, above.number(axis, ctx)) for axis in ("x", "y")]
        return [(axis, _decimal_text(box.number(axis, ctx) - offset)) for axis, offset in offsets if offset != 0]
    own_x, own_y = box.pivot_point(ctx)
    above_x, above_y = above.pivot_point(ctx)
    # From the pivot of the node above to that of the box, in the scene
    dx = float(box.number("x", ctx)) + own_x - float(above.number("x", ctx)) - above_x
    dy = float(box.number("y", ctx)) + own_y - float(above.number("y", ctx)) - above_y
    angle = math.radians(float(turn))
    cos, sin = math.cos(angle), math.sin(angle)
    x = dx * cos + dy * sin + above_x - own_x
    y = -dx * sin + dy * cos + above_y - own_y
    return [("x", _computed_text(x)), ("y", _computed_text(y)), ("rotation", _decimal_text(box.number("rotation", ctx) - turn))]


def _make_relative(box: _Box, above: _Box, ctx) -> None:
    try:
        values = _relative_values(box, above, ctx)
    except InvalidOperation:
        return
    transform = box.transform
    changes = []
    for name, text in values:
        before = transform.get(name)
        if before == text or (before is None and text == "0"):
            continue
        transform.set(name, text)
        changes.append(f"{name} {before if before is not None else DEFAULTS[name]} to {text}")
    what = ", ".join(changes) if changes else "the same numbers"
    ctx.report(transform, f"{TRANSFORM}: measured from the node above now ({what}); code that writes this position writes it from there too")


def _note_instance(node, ctx) -> None:
    placed = []
    for kind, names in ((TRANSFORM, PLACE_FIELDS), (RECT, RECT_FIELDS)):
        for entry in _entries(node, kind):
            placed += [name for name in entry.attribute_names() if name in names]
    if placed:
        ctx.report(node, f'<node ref="{node.get("ref")}">: the override sets {", ".join(placed)}. Nodes nested in the node file follow the instance now: if it has any, check where they stand')


def _nest(node, above, ctx) -> None:
    """Converts `node` and what is below it; `above` is the box of the nearest node above that has a transform, or None."""
    if _is_instance(node):
        _note_instance(node, ctx)
        return
    if node.has("ref"):
        ctx.report(node, f'<node ref="{node.get("ref")}"> inside <children>: the engine expands no reference there, so it is converted as the inline node it loads as. An instance has to stand directly in <nodes>')
    rects = _entries(node, RECT)
    boxes = [_Box(transform, rects[0] if rects else None) for transform in _entries(node, TRANSFORM)]
    if above is not None:
        for box in boxes:
            _make_relative(box, above, ctx)
    children = node.child("children")
    if children is not None:
        for child in children.elements:
            if child.name == "node":
                _nest(child, boxes[0] if boxes else above, ctx)


def _degrees_of(text: str):
    """The number `text` writes, or None for what is no finite single precision number."""
    try:
        value = Decimal(text.strip())
    except InvalidOperation:
        return None
    return float(value) if value.is_finite() and abs(value) <= FLOAT32_MAX else None


def _quaternion_of(degrees: float) -> str:
    half = math.radians(degrees) / 2
    z, w = (_computed_text(value, QUATERNION_ZERO_BELOW) for value in (math.sin(half), math.cos(half)))
    return f'<rotation x="0" y="0" z="{z}" w="{w}"/>'


def _make_quaternion(transform, is_override: bool, ctx) -> None:
    text = transform.get("rotation")
    if text is None:
        return
    degrees = _degrees_of(text)
    if degrees is None:
        ctx.fail(transform, f'{TRANSFORM}: rotation="{text}" is not a number')
        return
    transform.remove("rotation")
    if degrees == 0 and not is_override:
        ctx.report(transform, f"{TRANSFORM}: removed rotation {text}, the default")
        return
    transform.add_child(NO_TURN if degrees == 0 else _quaternion_of(degrees), 0)
    ctx.report(transform, f"{TRANSFORM}: rotation {text} is a quaternion now")


@step(6, "transform-3d")
def run(doc, ctx):
    for components in doc.find_all(_is_components_of_a_node):
        move = _move_in_an_override if _is_instance(components.parent) else _move_in_a_node
        for transform in _components_of_type(components, TRANSFORM):
            fields = [(name, value) for name, value in transform.items() if name in RECT_FIELDS]
            move(components, transform, fields, ctx)
    # The boxes are whole in the rects now
    for node in doc.find_all(lambda e: e.name == "node" and (e.parent is None or e.parent.name == "nodes")):
        _nest(node, None, ctx)
    # The turns are still degrees until here: the relative places are computed from them
    for components in doc.find_all(_is_components_of_a_node):
        for transform in _components_of_type(components, TRANSFORM):
            _make_quaternion(transform, _is_instance(components.parent), ctx)
