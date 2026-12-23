# Review follow-ups (engine): editor widget defects

- Version: 1.14.1
- Entry: engine-review-followups
- Merge: 4
- Date: 2026-12-23
- Bump: patch

## Changed
- Experimental: `artgen_generate` and `artgen_setup` no longer answer `artgen_busy` for a set that only waits for a provider that is not ready. Adapt: nothing.
- The asset browser says when the cooked form (`.bin`) of a deleted or renamed node file stays and still answers to its old reference. Adapt: nothing.
- Panel assets: a popup hidden by `visible` closes and no longer blocks its panel, an enum picked from a list is written, and every write from outside reaches its text field. Adapt: nothing.
- The remote editor no longer holds back received values after a change of selection; the string table lists each string once; the art panel, the phone bar and the scene editor's file status allocate nothing in a steady frame. Adapt: nothing.
