# Scripts: broken links are reported, and the guide teaches components that know no names

- Version: 1.36.0
- Entry: script-components-guide
- Date: 2026-12-24
- Bump: minor

## Added
- `warn(...)` in scripts. The answers of the control API carry the warnings as `scriptWarnings`, beside `scriptErrors`; a warning stops nothing.
- `declared` of a `ScriptComponent` shows `min`, `max`, `tooltip` and `optional` of a field.
- `scene_set` takes a three-component vector as one text, `"x,y,z"`.
- The scripting guide for agents has recipes for a component that knows no names and for many objects of one kind.

## Changed
- Experimental: a script field of the type `node` or `nodes` that is not set, or that names no node, is reported by the component's `warning`, by `content_validate` and as an error line in Play; the script goes on. Write `optional = true` in the declaration of a link that may stay empty.
- Experimental: a finding of `content_validate` about a script names its file, `ScriptComponent '<script>': `, also when the node has one script.
