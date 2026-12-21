#include "JsonWriteMath.h"

#include <BECore/Math/IVec2.h>
#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Quatd.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec2d.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Math/Vec4d.h>

namespace BECore::JsonWrite {

    // By hand: this is the native leaf of the generated writer (`JsonWriteReflect.h` calls it for a `Math` type), so nothing below it is left to reflect.
    // The keys of every overload are in byte order, the order of the generated writers.

    void WriteMath(JsonWriter& w, const Vec2& value) {
        w.BeginObject();
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Vec3& value) {
        w.BeginObject();
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.Member("z", value.z);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Vec4& value) {
        w.BeginObject();
        w.Member("w", value.w);
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.Member("z", value.z);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const IVec2& value) {
        w.BeginObject();
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Quat& value) {
        w.BeginObject();
        w.Member("w", value.w);
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.Member("z", value.z);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Color& value) {
        w.BeginObject();
        w.Member("a", value.a);
        w.Member("b", value.b);
        w.Member("g", value.g);
        w.Member("r", value.r);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Rect& value) {
        w.BeginObject();
        w.Member("h", value.h);
        w.Member("w", value.w);
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Vec2d& value) {
        w.BeginObject();
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Vec3d& value) {
        w.BeginObject();
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.Member("z", value.z);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Vec4d& value) {
        w.BeginObject();
        w.Member("w", value.w);
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.Member("z", value.z);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Quatd& value) {
        w.BeginObject();
        w.Member("w", value.w);
        w.Member("x", value.x);
        w.Member("y", value.y);
        w.Member("z", value.z);
        w.EndObject();
    }

    void WriteMath(JsonWriter& w, const Mat4d& value) {
        w.BeginObject();
        // The names are in byte order already (m00 < m01 < ... < m33), the order of the generated writers
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                w.Member(Mat4d::kElementNames[row * Mat4d::kDimension + column], value(row, column));
            }
        }
        w.EndObject();
    }

}  // namespace BECore::JsonWrite
