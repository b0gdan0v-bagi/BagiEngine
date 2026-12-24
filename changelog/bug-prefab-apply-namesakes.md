# Prefabs: "Apply to prefab" leaves the namesakes of a removed child or script alone

- Version: 1.37.2
- Entry: bug-prefab-apply-namesakes
- Date: 2026-12-24
- Bump: patch

## Changed
- "Apply to prefab" no longer deletes or changes another child node of the same name, or another script of the same file, than the one a person edited, also across several instances. Where namesakes cannot be told apart, it refuses them with that reason.
