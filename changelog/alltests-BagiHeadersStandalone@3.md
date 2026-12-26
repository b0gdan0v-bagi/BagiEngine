# alltests: BagiHeadersStandalone fails

- Version: 1.18.1
- Entry: alltests-BagiHeadersStandalone
- Merge: 3
- Date: 2026-12-23
- Bump: patch

## Changed
- `IComponent.h`, and so every header of a component, compiles alone again: the body of `IComponent::DropNestedDefaults()` is in the `.cpp`. Adapt: nothing.
