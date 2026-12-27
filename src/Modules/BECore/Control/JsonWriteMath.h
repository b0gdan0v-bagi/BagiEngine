#pragma once

#include <BECore/Control/JsonWriter.h>

/**
 * @file JsonWriteMath.h
 * @brief The `Math` value types written into a JsonWriter as the object `Serialize` makes: one number per component, keys sorted.
 *
 * `SaveField` (JsonWriteReflect.h) calls these for a field of such a type and for the elements of a sequence of them (all have at least two
 * components, so an element never collapses to a scalar). The types are only declared here: this header is included by every generated file, the
 * definitions include the types. `Mat4` has no `Serialize` (a transform is built, never stored) and no writer; `Mat4d` has both (a double matrix is kept in
 * reflected fields), and so have the double vectors and `Quatd`.
 *
 * These stay hand-written on purpose: they are the native leaf of the generated writer. The `Math` types have a `Serialize` and no `BE_CLASS`, so
 * the generator has nothing to emit for them, and reflecting them would only move the same lines.
 *
 * A new `Math` type with a `Serialize` needs its overload here, or a reflected field of it takes the bridge.
 */

namespace BECore {

    struct Color;
    struct IVec2;
    struct Mat4d;
    struct Quat;
    struct Quatd;
    struct Rect;
    struct Vec2;
    struct Vec2d;
    struct Vec3;
    struct Vec3d;
    struct Vec4;
    struct Vec4d;

}  // namespace BECore

namespace BECore::JsonWrite {

    void WriteMath(JsonWriter& w, const Vec2& value);
    void WriteMath(JsonWriter& w, const Vec3& value);
    void WriteMath(JsonWriter& w, const Vec4& value);
    void WriteMath(JsonWriter& w, const IVec2& value);
    void WriteMath(JsonWriter& w, const Quat& value);
    void WriteMath(JsonWriter& w, const Color& value);
    void WriteMath(JsonWriter& w, const Rect& value);
    void WriteMath(JsonWriter& w, const Vec2d& value);
    void WriteMath(JsonWriter& w, const Vec3d& value);
    void WriteMath(JsonWriter& w, const Vec4d& value);
    void WriteMath(JsonWriter& w, const Quatd& value);
    void WriteMath(JsonWriter& w, const Mat4d& value);

    /// The type itself has a `WriteMath` overload. A conversion to a `Math` type does not count: a type derived from one (`PhysicsVec3`, `UIColor`) has a
    /// saved form of its own
    template <typename T>
    concept HasWriteMath = requires {
        static_cast<void (*)(JsonWriter&, const T&)>(&WriteMath);
    };

}  // namespace BECore::JsonWrite
