# Inspector: a UIColor inside a container is edited past its token

- Version: 0.31.22
- Entry: uicolor-container-inspector
- Date: 2026-11-30
- Bump: patch

## Changed
- A `UIColor` edited in the inspector drops its theme token also when it is an element of a `Vector`, `Optional`, `Map` or `Variant`, not only as a field: its editing rule is the member `UIColor::VisitProperties`; the free `PropVisit::Visit(IPropertyVisitor&, UIColor&, StringView)` is gone. A free `PropVisit::Visit` declared after `PropertyVisitorDispatch.h` serves only a field of exactly its type, never a container element. Adapt: a game type with an editing rule of its own gives it as a member (`VisitProperties` or `AcceptPropertyVisitor`); a call of the removed overload becomes `color.VisitProperties(v)` inside `BeginCompound` / `EndCompound`.
