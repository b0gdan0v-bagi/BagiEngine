#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/IVec2.h>
#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Quatd.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec2d.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Math/Vec4d.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIColor.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::ScriptTestData {

    // =========================================================================
    // Reflected test data of the script host and of its bindings. The .gen.hpp is generated from this header and included in
    // ScriptHostTest.cpp only. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    CORE_ENUM(ScriptMode, uint8_t, Idle, Walk, Run)

    struct ScriptLeaf {
        BE_CLASS(ScriptLeaf)

        BE_REFLECT_FIELD int32_t value = 1;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 10)) float ratio = 0.5f;
        BE_REFLECT_FIELD String label = "leaf";
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t serial = 9;
        BE_REFLECT_FIELD Vec3 spot;
    };

    struct ScriptDerived : ScriptLeaf {
        BE_CLASS(ScriptDerived)

        BE_REFLECT_FIELD int32_t extra = 4;
    };

    struct ScriptNode {
        BE_CLASS(ScriptNode)

        BE_REFLECT_FIELD int32_t level = 2;
        BE_REFLECT_FIELD ScriptLeaf leaf;
    };

    struct ScriptItem {
        BE_CLASS(ScriptItem)

        BE_REFLECT_FIELD int32_t id = 0;
        BE_REFLECT_FIELD String name;
    };

    /// One method for each kind of parameter and of result; a call that runs counts itself, so a refused one leaves `calls` as it was
    struct ScriptTool {
        BE_CLASS(ScriptTool)

        BE_REFLECT_FIELD int32_t calls = 0;

        /// Run by `Wrap` before it returns, so a test can call back into the host
        void (*inner)(void*) = nullptr;
        void* context = nullptr;

        BE_FUNCTION bool Not(bool flag) {
            ++calls;
            return !flag;
        }

        BE_FUNCTION int32_t Add(int32_t first, int32_t second) {
            ++calls;
            return first + second;
        }

        BE_FUNCTION uint64_t Widen(uint8_t small, uint64_t big) {
            ++calls;
            return small + big;
        }

        BE_FUNCTION int64_t Negate(int16_t value) {
            ++calls;
            return -static_cast<int64_t>(value);
        }

        BE_FUNCTION float Half(float value) {
            ++calls;
            return value / 2.0f;
        }

        BE_FUNCTION double Twice(double value) {
            ++calls;
            return value * 2.0;
        }

        BE_FUNCTION String Echo(const String& text) {
            ++calls;
            return text;
        }

        BE_FUNCTION String Wrap(const String& text) {
            ++calls;
            if (inner != nullptr) {
                inner(context);
            }
            return text;
        }

        BE_FUNCTION uint64_t Length(const FixedString<4, false>& text) {
            ++calls;
            return text.size();
        }

        BE_FUNCTION ScriptMode Next(ScriptMode mode) {
            ++calls;
            return mode == ScriptMode::Idle ? ScriptMode::Walk : ScriptMode::Run;
        }

        BE_FUNCTION Vec2 Planar(const Vec2& value) {
            ++calls;
            return {value.y, value.x};
        }

        BE_FUNCTION Vec3 Sum(const Vec3& first, Vec3 second) {
            ++calls;
            return first + second;
        }

        BE_FUNCTION Vec4 Weights(const Vec4& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION IVec2 Cell(const IVec2& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION Quat Turn(const Quat& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION Rect Area(const Rect& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION Color Tint(const Color& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION Vec2d PlanarDouble(const Vec2d& value) {
            ++calls;
            return {value.y, value.x};
        }

        BE_FUNCTION Vec3d SumDouble(const Vec3d& first, Vec3d second) {
            ++calls;
            return first + second;
        }

        BE_FUNCTION Vec4d WeightsDouble(const Vec4d& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION Quatd TurnDouble(const Quatd& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION Optional<int32_t> Maybe(const Optional<int32_t>& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION Optional<Vec3> MaybeSpot(const Optional<Vec3>& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION Optional<Vec3d> MaybeSpotDouble(const Optional<Vec3d>& value) {
            ++calls;
            return value;
        }

        BE_FUNCTION void Place(const Mat4d& /*transform*/) {
            ++calls;
        }

        BE_FUNCTION void Touch() {
            ++calls;
        }

        BE_FUNCTION int32_t Count() const {
            return calls;
        }

        BE_FUNCTION void Name(const PoolString& name) {
            ++calls;
            named = name;
        }

        BE_FUNCTION PoolString Named() const {
            return named;
        }

        BE_FUNCTION void Take(const Vector<int32_t>& numbers) {
            calls += static_cast<int32_t>(numbers.size()) + 1;
        }

        BE_FUNCTION Vector<int32_t> List() {
            ++calls;
            return {};
        }

        BE_FUNCTION ScriptItem Item() {
            ++calls;
            return {};
        }

        BE_FUNCTION ScriptTool* Self() {
            ++calls;
            return this;
        }

        PoolString named;
    };

    /// Tools held by value, the guarded ones too
    struct ScriptWorkshop {
        BE_CLASS(ScriptWorkshop)

        BE_REFLECT_FIELD ScriptTool tool;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) ScriptTool frozen;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) ScriptTool buried;
    };

    /// One field of each kind a script can reach, the guarded ones, and objects held by value
    struct ScriptBox {
        BE_CLASS(ScriptBox)

        BE_REFLECT_FIELD bool flag = false;
        BE_REFLECT_FIELD int8_t i8 = -8;
        BE_REFLECT_FIELD int16_t i16 = -16;
        BE_REFLECT_FIELD int32_t i32 = -32;
        BE_REFLECT_FIELD int64_t i64 = -64;
        BE_REFLECT_FIELD uint8_t u8 = 8;
        BE_REFLECT_FIELD uint16_t u16 = 16;
        BE_REFLECT_FIELD uint32_t u32 = 32;
        BE_REFLECT_FIELD uint64_t u64 = 64;
        BE_REFLECT_FIELD float ratio = 0.25f;
        BE_REFLECT_FIELD double wide = 0.125;
        BE_REFLECT_FIELD ScriptMode mode = ScriptMode::Walk;
        BE_REFLECT_FIELD String text = "text";
        BE_REFLECT_FIELD FixedString<8, false> tag;
        BE_REFLECT_FIELD PoolString name;

        BE_REFLECT_FIELD Vec2 planar;
        BE_REFLECT_FIELD Vec3 spatial;
        BE_REFLECT_FIELD Vec4 weights;
        BE_REFLECT_FIELD IVec2 cell;
        BE_REFLECT_FIELD Quat turn;
        BE_REFLECT_FIELD Rect area;
        BE_REFLECT_FIELD Color tint;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 10)) Vec2 bounded;

        BE_REFLECT_FIELD Vec2d planarDouble;
        BE_REFLECT_FIELD Vec3d spatialDouble;
        BE_REFLECT_FIELD Vec4d weightsDouble;
        BE_REFLECT_FIELD Quatd turnDouble;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 10)) Vec3d boundedDouble;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 100)) int32_t health = 50;
        BE_REFLECT_FIELD ScriptNode node;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) ScriptNode frozen;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) ScriptNode buried;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t locked = 7;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) int32_t secret = 8;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) Vec2 anchor;

        BE_REFLECT_FIELD Vector<int32_t> numbers;
        BE_REFLECT_FIELD Vector<ScriptItem> items;
        BE_REFLECT_FIELD Optional<int32_t> maybe;
        BE_REFLECT_FIELD Optional<Vec3> maybeSpot;
    };

    /// Another object a root may give: `node` sits elsewhere in it than in `ScriptBox`
    struct ScriptOtherBox {
        BE_CLASS(ScriptOtherBox)

        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD ScriptNode node;
    };

    struct ScriptSwatch {
        BE_CLASS(ScriptSwatch)

        BE_REFLECT_FIELD UIColor color;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) UIColor frame;
    };

    /// UI colours held by value and behind a list, with a plain `Color` beside them
    struct ScriptPalette {
        BE_CLASS(ScriptPalette)

        BE_REFLECT_FIELD UIColor fill{10, 20, 30, 40};
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) UIColor sealed;
        BE_REFLECT_FIELD Color plain;
        BE_REFLECT_FIELD Vector<ScriptSwatch> swatches;
    };

}  // namespace BECore::ScriptTestData
