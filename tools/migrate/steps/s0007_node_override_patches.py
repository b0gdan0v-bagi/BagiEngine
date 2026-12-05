"""Step 7 to 8: a `<node ref>` may carry the patch elements `patch-set`, `patch-add` and `patch-remove`, inside a `component` of its overrides and as its own children
(`BECore/Scene/Overrides/CLAUDE.md`).

The step rewrites nothing and refuses nothing: every override of version 7 means what it did. The version moves because an engine of version 7 would take a `patch-set` inside a
component override for a field of the component and ignore it, so a file that may hold one must not be read by it.
"""

from migrate import step


@step(7, "node-override-patches")
def run(doc, ctx):
    pass
