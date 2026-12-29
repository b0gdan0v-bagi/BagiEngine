# The XSD accepts the element names a config file gives its lists

- Version: 1.97.1
- Entry: xsd-list-element-names
- Date: 2026-12-29
- Bump: patch

## Changed
- `tools/schema/schema_to_xsd.py`: a list the engine reads under any element name (`<track>`, `<move>`, `<rule>`) accepts `item`, the singular of its field and the names the file already uses. Before, it accepted `item` only and called a right file wrong. A name first written later needs a new export.
- `build_xsd()` takes `child_names`, the names found in the file.
