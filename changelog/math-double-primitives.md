# Math: Vec2/Vec3/Vec4/Mat4/Quat are float only; no double-precision twins for a scientific app's reflected fields

- Version: 0.60.0
- Entry: math-double-primitives
- Date: 2026-12-21
- Bump: minor

## Added
- `Vec2d`, `Vec3d`, `Vec4d`, `Mat4d` and `Quatd` (`BECore/Math/`): the double-precision twins of the float types, with
  explicit conversions only (`Vec3d(v)` widens, `ToFloat()` narrows). Rendering stays float.
- Reflected fields of these types work in XML and binary serialization, the control API with full precision, the schema
  and the editor's inspector.
- Scripts read and write `Vec2d`, `Vec3d`, `Vec4d` and `Quatd` as tables with double precision; a Luau `vector` is
  refused for them. `Mat4d` is no script value.

## Changed
- `MathType` and `ScriptValue` have four new alternatives (`Vec2d`, `Vec3d`, `Vec4d`, `Quatd`). Adapt: a game's own
  exhaustive `switch` over `MathType` or visitor over `ScriptValue` handles them.
