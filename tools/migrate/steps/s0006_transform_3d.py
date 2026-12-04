"""Step 6 to 7: the TransformComponent of a scene node places it; the size and the pivot of its box are the RectComponent's alone.

    <component type="TransformComponent" x="10" y="20" width="64" height="32" pivotX="0"/>
becomes
    <component type="TransformComponent" x="10" y="20"/>
    <component type="RectComponent" width="64" height="32" pivotX="0"/>

It matches a TransformComponent in the `components` of a `node` (an inline node, a node of `<children>`, a node file, an override of a `<node ref>`).

- A node: `width`, `height`, `pivotX` and `pivotY` move into a RectComponent added after the transform, also when none of them is written: a transform without them was a box of 1 by 1
  about its centre, which is what an empty RectComponent says, and an override of a reference needs the component to be in the node file. A node that already has a RectComponent keeps
  it: the engine read its values, so the four attributes of the transform are dropped.
- An override of a `<node ref>`: the attributes move into a RectComponent entry added after the transform entry, and a transform entry with nothing left is dropped. An override that
  already has a RectComponent entry overrides a node file that holds one (an entry for a component the file lacks drops the reference), so the engine read the rect and the transform's
  four attributes of the override are dropped. Without such an entry the step cannot see whether the node file held a RectComponent at version 6 (it reads one file); if it did, the
  engine ignored these attributes until now, so every such override is noted to be checked.

Nothing is refused.
"""

from migrate import step
from xmltext import escape_attribute

TRANSFORM = "TransformComponent"
RECT = "RectComponent"
RECT_FIELDS = ("width", "height", "pivotX", "pivotY")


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


@step(6, "transform-3d")
def run(doc, ctx):
    for components in doc.find_all(_is_components_of_a_node):
        move = _move_in_an_override if components.parent.has("ref") else _move_in_a_node
        for transform in _components_of_type(components, TRANSFORM):
            fields = [(name, value) for name, value in transform.items() if name in RECT_FIELDS]
            move(components, transform, fields, ctx)
