# Math

Small value types, header-only except `Color`: `Vec2`, `IVec2`, `Vec3`, `Vec4`, `Mat4`, `Quat`, `Rect`, `Affine2D`, `Color`, `Ray3`, `Aabb`, `Frustum`. `Vec2`, `Rect` and `Affine2D` (a 2D affine map; `a * b` applies `b` first, a positive turn takes +X toward +Y) are the 2D scene's; `IVec2` is its integer grid twin (explicit conversions to and from `Vec2`, truncating toward zero); `Vec3`, `Vec4`, `Mat4` and `Quat` are the 3D renderer's (`Renderer/Render3D/`, `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D"). Every type but `Mat4`, `Affine2D` (a transform is built, never stored in a config), `Ray3`, `Aabb` and `Frustum` has the `Serialize` / `Deserialize` / `VisitProperties` templates; a new type with a `Serialize` also needs a `WriteMath` overload in `Control/JsonWriteMath.h` (the JSON writer of a reflected field), or its fields write through the slower bridge (`WriteSerializedMember`: a scratch `String`).

`Vec2d`, `Vec3d`, `Vec4d`, `Mat4d` and `Quatd` are the same types over `double` (data a float cannot hold: scientific values, large coordinates; rendering stays float). They are separate types, not a template over the scalar, and nothing converts implicitly: `Vec3d(v)` widens a `Vec3` exactly, `ToFloat()` narrows and rounds, and there is no conversion operator (the same for `Mat4d` and `Quatd`). The layout hash of a file (`Reflection/SchemaHash.h`) names an opaque field by its kind, so a field turned from `Vec3` into `Vec3d` keeps the hash: the readers of text widen what the float wrote, a binary of the old type is refused as a type mismatch and cooked again. A `Lerp` takes a `double` `t`, so the vectors and `Quatd` are `Tweenable`, but `TweenManager` can start a tween of `Vec2d` only (`Vec3d`, `Vec4d` and `Quatd`: two values do not fit `kTweenApplyBytes`). Their conventions are the 3D ones below, in `double`; the thresholds of `Quatd` (the Euler pole, the `Slerp` linear branch) are scaled to it. Unlike `Mat4`, `Mat4d` has the `Serialize` templates (16 attributes `m<row><column>`): a double matrix is kept in reflected fields. Scripts take the double vectors and `Quatd` whole, not `Mat4d` (`Scripting/CLAUDE.md`, "Values"). All five have their `WriteMath` (`Control/JsonWriteMath.h`), `Mat4d` included, so a reflected field of them and a control answer write natively with the shortest round-trip text.

`Affine2D::Compose` and `Decompose` go between a map and its `Parts` (translation, turn, scale, shear). The shear is there because an uneven scale over a turn makes one, which a turn and a scale cannot say. A map has one answer from `Decompose` (the x scale is positive, a mirror is a negative y scale), so compare maps or decomposed parts, never the parts a map was built from.

`Ray3` is a 3D ray whose direction is not normalized: a parameter survives an affine map, so a pick compares hits of meshes of different scales. `Camera3D::MakeRay()` gives one whose parameter is the view depth.

`Aabb` is an axis-aligned box (`TransformBounds()`: the box around it moved; `TransformCenterExtents()`: the same as center and half size, the form a plane test takes, also of a box already in that form, `CenterExtentsOf()`). `Frustum` is what a `projection * view` keeps, perspective or orthographic; its box and sphere tests are for culling, so they err toward keeping; `Contains()` (all of what another matrix keeps, or all of an `Aabb`, is inside) errs toward no. Code that culls very many boxes keeps them in `AabbBlock`s and calls `IntersectsEach()`: portable code that the compiler vectorizes while the lane loop has no branch.

`AlignUp` (`NumberUtils.h`) takes a power of two alone.

`MakeSinCos` (`SinCos.h`) is the sine and the cosine inline, for code that turns very many things a frame; elsewhere `std::sin` and `std::cos` do.

A turn written in degrees (a script's, a control client's) becomes a `Quat` in `QuatDegrees.h` alone: with `MakeSinCos` and without floating-point contraction, since physics reads the result.

`Color::ParseColorFromString` reads the text `r,g,b,a` (four whole numbers 0..255) and gives nothing for any other text: a bad channel is never read as 0.

## 3D conventions

One set for the scene, `Renderer3D` and every backend, so no matrix has a variant per backend. A test pins each by numbers (`tests/BECore/Mat4Test.cpp`).

- `float`, **right-handed**, **Y up** in the world; the camera looks down **-Z** in view space. `Cross(X, Y) == Z`.
- **A 2D scene** is the same right-handed space looked at along +Z with up -Y: +X is right, **+Y is down** and a positive turn about +Z is clockwise on the screen. Its picture is the XY projection (`TransformComponent`, `Scene/CLAUDE.md`, "Transform hierarchy"); "Y up" above is the 3D camera's world.
- **Angles are radians** in the math types. The scene's degrees (`SetRotationDegrees`) stay in the scene (and 2D `DrawTransform::rotation` is degrees, clockwise on screen: a different thing); what turns them into radians multiplies by `kDegreesToRadians` (`Angles.h`); `kDegreesInOneRadian` is the way back.
- `Mat4` is **column-major in memory** (`Data()[12..14]` are the translation), **column vectors**, `Mat4 * Vec4`; `a * b` applies `b` first (`Translation * Rotation` rotates, then moves). The bytes go to a constant buffer as they are; a Slang shader declares `float4x4` with its default column-major storage and uses `mul(M, v)` (checked, rule file).
- **Clip space:** depth **0 to 1** (Vulkan, Metal, D3D), Y **up** as in Metal and D3D. The Vulkan backend flips with a negative-height viewport; the matrices stay the same. `Perspective()` maps `near` to depth 0 and `far` to 1; `Orthographic()` takes distances along -Z.
- `Mat4::Inverse()` is an `Optional` (`nullopt` when singular), `Normalized()` of a zero vector is zero (no NaN).
- `Quat` is `{x, y, z, w}` with `w` the scalar part, **unit**, Hamilton product, `a * b` applies `b` first like `Mat4`. `q` and `-q` are one rotation but not `==`; `Slerp` takes the short way. Its `Lerp` (so it is `Tweenable`) is `Slerp` with the ends given back exactly. Three angles (`FromEuler`, `ToEuler`; x pitch, y yaw, z roll) apply as `Ry * Rx * Rz`; at pitch +-90 degrees `ToEuler` answers roll 0.
- Colors in the 3D constants are linear floats; `Color` stays sRGB bytes (`SrgbToLinear()`, `Renderer/Render3D/Renderer3DConstants.h`).
