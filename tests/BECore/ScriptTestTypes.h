#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/IVec2.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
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

}  // namespace BECore::ScriptTestData
