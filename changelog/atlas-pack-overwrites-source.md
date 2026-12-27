# Pack of an atlas overwrites a source picture

- Version: 1.85.10
- Entry: atlas-pack-overwrites-source
- Date: 2026-12-27
- Bump: patch

## Changed
- Pack of a sprite atlas is refused with a status message when the picture at `assets/atlases/<group>.png` is the source of a member or of any packed sprite, or when it is a picture not known as the atlas's own (no sprite is packed on it, the group has no pack record and its pixels differ from the new ones). Before, the source picture was replaced at once and could not be brought back. The same holds for `spriteLibrary.pack`, an Accept of the Generate panel and `asset_import` with `replace`.
