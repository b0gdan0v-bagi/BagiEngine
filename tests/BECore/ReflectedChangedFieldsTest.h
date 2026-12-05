#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/New.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::Tests::ReflectedChangedFieldsData {

    // Reflected test data of ReflectedChangedFieldsTest; the .gen.hpp is included in its .cpp only

    CORE_ENUM(ChangedFieldsMode, uint8_t, Calm, Wild)

    /// Flat in a file, and its load always runs: without its attribute it reads as 0, whatever the owner's default holds
    struct ChangedFieldsFlat {
        int32_t amount = 0;
    };

}  // namespace BECore::Tests::ReflectedChangedFieldsData

namespace BECore::Ser {

    template <>
    struct DataAccessor<Tests::ReflectedChangedFieldsData::ChangedFieldsFlat> {
        static void Save(ISerializer& s, const Tests::ReflectedChangedFieldsData::ChangedFieldsFlat& value, StringView /*key*/) {
            s.WriteAttribute("flatAmount", value.amount);
        }

        static bool Load(IDeserializer& d, Tests::ReflectedChangedFieldsData::ChangedFieldsFlat& value, StringView /*key*/) {
            int32_t amount = 0;
            d.ReadAttribute("flatAmount", amount);
            value.amount = amount;
            return true;
        }
    };

}  // namespace BECore::Ser

namespace BECore::PropVisit {

    inline bool Visit(IPropertyVisitor& /*v*/, Tests::ReflectedChangedFieldsData::ChangedFieldsFlat& /*value*/, StringView /*key*/) {
        return false;
    }

}  // namespace BECore::PropVisit

namespace BECore::Tests::ReflectedChangedFieldsData {

    struct ChangedFieldsInner {
        BE_CLASS(ChangedFieldsInner)

        BE_REFLECT_FIELD int32_t first = 1;
        BE_REFLECT_FIELD int32_t second = 2;
        BE_REFLECT_FIELD Optional<int32_t> maybe = 4;
        BE_REFLECT_FIELD Vector<int32_t> notes;
    };

    class ChangedFieldsShape : public RefCounted {
        BE_CLASS(ChangedFieldsShape, FACTORY_BASE, ELEMENT = shape)
    public:
        BE_REFLECT_FIELD int32_t id = 0;
        BE_REFLECT_FIELD String label{"shape"};
    };

    class ChangedFieldsCircle : public ChangedFieldsShape {
        BE_CLASS(ChangedFieldsCircle)
    public:
        BE_REFLECT_FIELD float radius = 1.0f;
        BE_REFLECT_FIELD ChangedFieldsInner inner;
    };

    /// A counted object no factory makes
    class ChangedFieldsItem : public RefCounted {
        BE_CLASS(ChangedFieldsItem)
    public:
        BE_REFLECT_FIELD int32_t count = 5;
        BE_REFLECT_FIELD String name{"item"};
    };

    struct ChangedFieldsParent {
        BE_CLASS(ChangedFieldsParent)

        BE_REFLECT_FIELD int32_t level = 3;
        BE_REFLECT_FIELD double weight = 1.5;
    };

    /// A field of every shape, with defaults of its own
    struct ChangedFieldsOwner : ChangedFieldsParent {
        BE_CLASS(ChangedFieldsOwner)

        ChangedFieldsOwner() {
            inner.first = 10;
            inner.second = 20;
            core = New<ChangedFieldsCircle>();
        }

        BE_REFLECT_FIELD BE_FIELD_ATTRS(required) int32_t serial = 7;
        BE_REFLECT_FIELD ChangedFieldsInner inner;
        BE_REFLECT_FIELD Optional<int32_t> bonus = 3;
        BE_REFLECT_FIELD Optional<String> motto;
        BE_REFLECT_FIELD Vector<int32_t> filled{1, 2};
        BE_REFLECT_FIELD ChangedFieldsFlat flat{5};
        BE_REFLECT_FIELD String title{"owner"};
        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD bool open = true;
        BE_REFLECT_FIELD ChangedFieldsMode mode = ChangedFieldsMode::Calm;
        BE_REFLECT_FIELD float ratio = 0.25f;
        BE_REFLECT_FIELD Array<int32_t, 3> seats{{1, 2, 3}};
        BE_REFLECT_FIELD Pair<int32_t, String> link{1, "one"};
        BE_REFLECT_FIELD HashMap<PoolString, int32_t> scores;
        BE_REFLECT_FIELD Map<int32_t, ChangedFieldsInner> rooms;
        BE_REFLECT_FIELD Variant<int32_t, ChangedFieldsInner> choice;
        BE_REFLECT_FIELD IntrusivePtr<ChangedFieldsItem> item;
        BE_REFLECT_FIELD IntrusivePtr<ChangedFieldsShape> core;
        BE_REFLECT_FIELD Vector<IntrusivePtr<ChangedFieldsShape>> shapes;
    };

}  // namespace BECore::Tests::ReflectedChangedFieldsData
