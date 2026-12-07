"""Step 7 to 8: a `<node ref>` may carry the patch elements `patch-set`, `patch-add` and `patch-remove`, inside a `component` of its overrides and as its own children, and one
inside `<children>` is a reference too (`BECore/Scene/Overrides/CLAUDE.md`).

It rewrites one shape: a `node` in the `children` of a `node`, at any depth, in a scene and in a node file, loses its attribute `ref`. Up to version 7 the engine expanded no
reference there, so it loaded as the inline node of what is written; from version 8 the same text is an instance of the node file. Every such node is noted, since an instance was
probably meant: making it one is a hand edit, which puts the `ref` back and keeps only what differs from the node file.

Every override of version 7 means what it did, and nothing is refused. The version moves because an engine of version 7 would take a `patch-set` inside a component override for a
field of the component and ignore it, so a file that may hold one must not be read by it.

A nested `ref` written at version 8 cannot be told from one of version 7, so this step must not meet its own version's files: the version stamp holds that.
"""

from migrate import step


def _is_nested_reference(element) -> bool:
    """A `<node ref>` that version 7 loaded as an inline node: a `node` in the `children` of a `node`."""
    if element.name != "node" or not element.has("ref"):
        return False
    children = element.parent
    return children is not None and children.name == "children" and children.parent is not None and children.parent.name == "node"


@step(7, "node-override-patches")
def run(doc, ctx):
    for node in doc.find_all(_is_nested_reference):
        ref = node.get("ref")
        node.remove("ref")
        ctx.report(node, f'<node ref="{ref}"> inside <children>: removed ref. Up to version 7 the engine expanded no reference there and loaded the inline node as written, which it still does. '
                         "To make it an instance, put the ref back and keep only what differs from the node file: what is written is read as overrides of it from now on")
