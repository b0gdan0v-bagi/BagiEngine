# An atomic write no longer follows a link left at its temporary name

- Version: 1.129.0
- Entry: atomic-write-follows-temp-link
- Date: 2027-01-02
- Bump: minor

## Added
- `CreateFreshFile(path)` (`BECore/File/File.h`): a new file for a temporary name. A file or a link that has the name is removed, never what the link names, and the create is exclusive.

## Changed
- Security: `WriteFileAtomically`, the restore points of a project and the editor's PNG writers replace a link at their temporary name. Before, a downloaded project that held such a link could have a file outside its folder overwritten by a save.
