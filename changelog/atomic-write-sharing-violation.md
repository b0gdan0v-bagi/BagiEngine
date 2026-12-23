# Files: an atomic write on Windows replaces a file that another reader has open

- Version: 1.11.1
- Entry: atomic-write-sharing-violation
- Date: 2026-12-23
- Bump: patch

## Changed
- On Windows `WriteFileAtomically` replaces a target that is open for reading; before, the write failed with a sharing violation. A refusal by another program that holds the file is tried again for up to 1 s, so such a call can block that long before it fails. Adapt: nothing.
- On Windows a file opened with `FileMode::Read` can be renamed or removed while it is open, as on the other platforms. Adapt: nothing.
