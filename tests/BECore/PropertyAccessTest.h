#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::PropertyAccessData {

    // =========================================================================
    // Reflected test data of GetProperty / SetProperty (PropertyAccessTest, CompiledPathTest). The .gen.hpp is generated from this
    // header and included in PropertyAccessTest.cpp only. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    CORE_ENUM(PaShade, uint8_t, Dark, Mid, Light)

    /// More values than a refusal lists
    CORE_ENUM(PaWide, uint8_t, W00, W01, W02, W03, W04, W05, W06, W07, W08, W09, W10, W11, W12, W13, W14, W15, W16, W17, W18, W19)

    struct PaWideHolder {
        BE_CLASS(PaWideHolder)

        BE_REFLECT_FIELD PaWide wide = PaWide::W00;
    };

    /// The deepest of three nested structs
    struct PaCore {
        BE_CLASS(PaCore)

        BE_REFLECT_FIELD int32_t depth = 3;
        BE_REFLECT_FIELD String label = "core";
    };

    struct PaMiddle {
        BE_CLASS(PaMiddle)

        BE_REFLECT_FIELD int32_t level = 2;
        BE_REFLECT_FIELD PaCore core;
    };

    struct PaTop {
        BE_CLASS(PaTop)

        BE_REFLECT_FIELD int32_t top = 1;
        BE_REFLECT_FIELD PaMiddle middle;
    };

    struct PaItem {
        BE_CLASS(PaItem)

        BE_REFLECT_FIELD int32_t id = 0;
        BE_REFLECT_FIELD String name;
    };

    struct PaNode : RefCounted {
        BE_CLASS(PaNode)

        BE_REFLECT_FIELD int32_t id = 9;
    };

    /// One field of every scalar kind, the three text types and an enum
    struct PaScalars {
        BE_CLASS(PaScalars)

        BE_REFLECT_FIELD bool flag = true;
        BE_REFLECT_FIELD int8_t i8 = -8;
        BE_REFLECT_FIELD int16_t i16 = -16;
        BE_REFLECT_FIELD int32_t i32 = -32;
        BE_REFLECT_FIELD int64_t i64 = -64;
        BE_REFLECT_FIELD uint8_t u8 = 8;
        BE_REFLECT_FIELD uint16_t u16 = 16;
        BE_REFLECT_FIELD uint32_t u32 = 32;
        BE_REFLECT_FIELD uint64_t u64 = 64;
        BE_REFLECT_FIELD float f32 = 0.5f;
        BE_REFLECT_FIELD double f64 = 0.25;
        BE_REFLECT_FIELD String text = "hello";
        BE_REFLECT_FIELD FixedString<4, false> fixedText;
        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD PaShade shade = PaShade::Mid;
    };

    /// Attributes: a range, a read-only and a hidden field, and containers of numbers with a range
    struct PaGuarded {
        BE_CLASS(PaGuarded)

        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _opacity = 0.5f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 10)) int32_t _ranged = 5;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t _locked = 11;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) int32_t _secret = 12;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly, hidden) int32_t _sealed = 13;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) PaCore _frozen;
        BE_REFLECT_FIELD PaCore open;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) PaCore _veiled;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 100)) Vector<int32_t> _percents;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) Vector<int32_t> _lockedList;
    };

    /// Every container and wrapper shape
    struct PaContainers {
        BE_CLASS(PaContainers)

        BE_REFLECT_FIELD Vector<PaItem> items;
        BE_REFLECT_FIELD Vector<int32_t> numbers;
        BE_REFLECT_FIELD HashMap<String, int32_t> table;
        BE_REFLECT_FIELD Map<int32_t, String> ordered;
        BE_REFLECT_FIELD Array<int32_t, 2> pairOfInts{};
        BE_REFLECT_FIELD Optional<int32_t> maybe;
        BE_REFLECT_FIELD Optional<PaItem> maybeItem;
        BE_REFLECT_FIELD Variant<int32_t, String> choice;
        BE_REFLECT_FIELD Pair<int32_t, String> entry;
        BE_REFLECT_FIELD IntrusivePtr<PaNode> node;
        BE_REFLECT_FIELD IntrusivePtr<PaNode> emptyNode;
        BE_REFLECT_FIELD Vector<IntrusivePtr<PaNode>> nodes;
    };

    class PaBase : public RefCounted {
        BE_CLASS(PaBase)

    public:
        PaBase() = default;
        ~PaBase() override = default;

        BE_REFLECT_FIELD int32_t baseValue = 1;
    };

    class PaDerived : public PaBase {
        BE_CLASS(PaDerived)

    public:
        PaDerived() = default;
        ~PaDerived() override = default;

        BE_REFLECT_FIELD int32_t ownValue = 2;
        BE_REFLECT_FIELD PaCore core;
    };

    /// Not reflected: it sits before the reflected base of `PaShifted`, so that the base subobject is not at offset 0
    struct PaPad {
        virtual ~PaPad() = default;

        int64_t padding[2]{};
    };

    class PaShifted : public PaPad, public PaBase {
        BE_CLASS(PaShifted)

    public:
        PaShifted() = default;
        ~PaShifted() override = default;

        BE_REFLECT_FIELD int32_t shiftedValue = 3;
    };

    /// Fields of the self-serializing engine value types: opaque to the reflection, told apart by their identity
    struct PaVectors {
        BE_CLASS(PaVectors)

        BE_REFLECT_FIELD Vec2 planar;
        BE_REFLECT_FIELD Vec3 spatial;
        BE_REFLECT_FIELD Color tint;
    };

    /// The base of a factory, as the element class of a list a client names the new object of
    class PaShape : public RefCounted {
        BE_CLASS(PaShape, FACTORY_BASE, ELEMENT = pashape)

    public:
        BE_REFLECT_FIELD int32_t size = 1;

        /// Runtime: set by the call a load makes after it has read an element
        bool initialized = false;

        void Initialize() {
            initialized = true;
        }
    };

    class PaCircle : public PaShape {
        BE_CLASS(PaCircle)

    public:
        BE_REFLECT_FIELD int32_t radius = 2;
    };

    struct PaShelf {
        BE_CLASS(PaShelf)

        BE_REFLECT_FIELD int32_t id = 7;
        BE_REFLECT_FIELD Vector<int32_t> list;
    };

    /// Every shape of a list an element is inserted into and removed from, and what is no list
    struct PaLists {
        BE_CLASS(PaLists)

        BE_REFLECT_FIELD Vector<int32_t> numbers;
        BE_REFLECT_FIELD Vector<PaShelf> shelves;
        BE_REFLECT_FIELD SmallVector<int32_t, 2> small;
        BE_REFLECT_FIELD FixedVector<int32_t, 2> fixedList;
        BE_REFLECT_FIELD Array<int32_t, 2> array{};
        BE_REFLECT_FIELD Optional<Vector<int32_t>> maybeList;
        BE_REFLECT_FIELD Vector<IntrusivePtr<PaShape>> shapes;
        BE_REFLECT_FIELD Vector<IntrusivePtr<PaNode>> nodes;
        BE_REFLECT_FIELD FixedVector<IntrusivePtr<PaNode>, 1> oneNode;
        BE_REFLECT_FIELD HashMap<String, int32_t> table;
        BE_REFLECT_FIELD PaCore core;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) Vector<int32_t> _locked;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) Vector<int32_t> _secret;
    };

    /// A reflected type with no property visitor
    struct PaEvent {
        BE_EVENT(PaEvent)

        BE_REFLECT_FIELD int32_t payload = 0;
    };

}  // namespace BECore::PropertyAccessData
