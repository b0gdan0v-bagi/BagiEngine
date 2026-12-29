# The HTML screen compiler reports everything it leaves out

- Version: 1.92.14
- Entry: web-compiler-silent-drops
- Date: 2026-12-29
- Bump: patch

## Changed
- A CSS property that an element does not read is reported in `:hover`, `:active`, `@media` and other state rules too, not only in the base rule. The warning names the property, its value, the tag and the line of the declaration.
- An HTML attribute that nothing reads is reported, a misspelt one included: `alt` with a text, `name`, `value` or `type` off an `<input>`, `src` off an `<img>`, `disabled` on a plain element. Nothing is said of `id`, `class`, `style`, `hidden`, `role`, `lang`, `xmlns` and `aria-*`.
- `pointer-events: none` on a button and the layout and text properties that a toggle, a segmented group, a chart, an input or a table drops are reported.
- These are warnings: a screen compiles to the same as before. Adapt: nothing; an app may see new `UIWebDocumentLoader` lines in its log.
