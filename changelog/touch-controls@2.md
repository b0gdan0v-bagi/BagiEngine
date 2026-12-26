# Export: the warning about touch knows the on-screen stick and button

- Version: 1.66.1
- Entry: touch-controls
- Merge: 2
- Date: 2026-12-26
- Bump: patch

## Changed
- The Android export no longer warns of an action or an axis that a `UITouchButtonComponent` or a `UITouchStickComponent` of the project feeds. A name the input map does not have, and a mouse axis, are still warned of.
