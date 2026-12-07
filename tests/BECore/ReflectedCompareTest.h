#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/Diff/ReflectedCompare.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <variant>

namespace BECore::Tests::ReflectedCompareData {

    // Reflected test data of ReflectedCompareTest; the .gen.hpp is included in its .cpp only

    CORE_ENUM(CompareMode, uint8_t, Plain, Fancy)

    struct CompareInner {
        BE_CLASS(CompareInner)

        BE_REFLECT_FIELD int32_t count = 1;
        BE_REFLECT_FIELD String note;
    };

    class CompareShape : public RefCounted {
        BE_CLASS(CompareShape, FACTORY_BASE, ELEMENT = shape)
    public:
        BE_REFLECTED_EQUALITY(CompareShape)

        BE_REFLECT_FIELD int32_t id = 0;
    };

    class CompareCircle : public CompareShape {
        BE_CLASS(CompareCircle)
    public:
        BE_REFLECT_FIELD float size = 1.0f;
    };

    /// The fields of CompareCircle under another type name
    class CompareSquare : public CompareShape {
        BE_CLASS(CompareSquare)
    public:
        BE_REFLECT_FIELD float size = 1.0f;
    };

    struct CompareParent {
        BE_CLASS(CompareParent)

        BE_REFLECT_FIELD int32_t level = 3;
    };

    struct CompareFixture : CompareParent {
        BE_CLASS(CompareFixture)
        BE_REFLECTED_EQUALITY(CompareFixture)

        BE_REFLECT_FIELD CompareInner inner;
        BE_REFLECT_FIELD Vector<int32_t> values{1, 2};
        BE_REFLECT_FIELD HashMap<PoolString, int32_t> scores;
        BE_REFLECT_FIELD Map<int32_t, String> labels;
        BE_REFLECT_FIELD Optional<CompareInner> extra;
        BE_REFLECT_FIELD Variant<std::monostate, int32_t, CompareInner> choice;
        BE_REFLECT_FIELD IntrusivePtr<CompareShape> shape;
        BE_REFLECT_FIELD Vector<IntrusivePtr<CompareShape>> shapes;
        BE_REFLECT_FIELD float ratio = 0.0f;
        /// No field of the reflection
        int32_t unmarked = 0;
    };

    /// What the pinned hash is taken of
    struct CompareGolden {
        BE_CLASS(CompareGolden)

        BE_REFLECT_FIELD int32_t level = 7;
        BE_REFLECT_FIELD String title{"golden"};
        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD bool open = true;
        BE_REFLECT_FIELD float ratio = -0.0f;
        BE_REFLECT_FIELD CompareMode mode = CompareMode::Fancy;
        BE_REFLECT_FIELD Vector<int32_t> values{3, 4};
        BE_REFLECT_FIELD HashMap<PoolString, int32_t> scores;
        BE_REFLECT_FIELD Optional<int32_t> missing;
        BE_REFLECT_FIELD CompareInner inner;
    };

    struct CompareSignal {
        BE_EVENT(CompareSignal)
    };

    struct CompareOtherSignal {
        BE_EVENT(CompareOtherSignal)
    };

}  // namespace BECore::Tests::ReflectedCompareData
