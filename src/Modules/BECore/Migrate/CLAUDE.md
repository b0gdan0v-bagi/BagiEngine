# Migrate (BECore)

Rewrites content files to the format the engine reads. Here: the lossless XML model a step edits (`XmlTextDocument.h`; `XmlTextParser.h` is its own). The steps, the runner and the command are `tools/migrate` (Python, `tools/migrate/CLAUDE.md`).

## The text model

A port of `tools/migrate/xmltext.py`. The step fixtures (`tools/migrate/tests/fixtures/`) compare bytes, so a change of its layout rules changes what a migration writes.

- **Unchanged is byte equal, an edit touches what it names.** A start tag is held as its parts (the whitespace before each attribute, the text around `=`, the quote, the raw value, the whitespace before the bracket) and everything else as source text, so the diff of a migration stays reviewable. pugixml would re-indent the file and rewrite every attribute.
- **About text, not XML semantics.** It finds the tags and no more: a byte above ASCII is a letter of a name, no entity is expanded, no DTD is read. A character reference that names no character stays as written.
- **New content looks like the file:** its line ending, and the indentation step of the parsed source.
- **The input is a file nobody trusts** (an older project). `Parse` refuses with line and column: not UTF-8, not well-formed, longer than `kMaxXmlDocumentBytes`, nested past `kMaxXmlDepth`. The document owns every element flat and nothing here recurses; the depth limit holds for edits too, so a walk over a model may recurse.
- **Refusal over half an edit:** `AddChild` and `ReplaceChildren` that answer an error changed nothing.
- **Trap:** `AddChild` to an element that stands inline and has no child elements drops its text and comments.
- Fuzz target `XmlText` (`tests/Fuzz/CLAUDE.md`), tests `tests/BECore/XmlTextDocumentTest.cpp`.
