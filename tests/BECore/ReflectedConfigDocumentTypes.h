#pragma once

#include <BECore/Cook/EditableConfigs.h>
#include <BECore/Format/Format.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Value.h>

namespace BECore::Tests {

    class ProbeDocumentItem : public RefCountedAtomic {
        BE_CLASS(ProbeDocumentItem, FACTORY_BASE, ELEMENT = item)
    public:
        ~ProbeDocumentItem() override = default;
    };

    class ProbeDocumentLeaf : public ProbeDocumentItem {
        BE_CLASS(ProbeDocumentLeaf)
    public:
        BE_REFLECT_FIELD int32_t weight = 1;
    };

    /// Reflects `enabled`, the attribute the factory loader reads too
    class ProbeDocumentSwitch : public ProbeDocumentItem {
        BE_CLASS(ProbeDocumentSwitch)
    public:
        BE_REFLECT_FIELD bool enabled = true;
    };

    /// A type with a factory list of its own
    class ProbeDocumentNest : public ProbeDocumentItem {
        BE_CLASS(ProbeDocumentNest)
    public:
        BE_REFLECT_FIELD Vector<IntrusivePtr<ProbeDocumentItem>> inner;
    };

    /// A list and a map
    class ProbeDocumentBag : public ProbeDocumentItem {
        BE_CLASS(ProbeDocumentBag)
    public:
        BE_REFLECT_FIELD Vector<int32_t> marks;
        BE_REFLECT_FIELD HashMap<String, int32_t> scores;
    };

    /// A value that may read the context of its document
    class ProbeDocumentReader : public ProbeDocumentItem {
        BE_CLASS(ProbeDocumentReader)
    public:
        BE_REFLECT_FIELD Value<int32_t> amount = 1;
    };

    /// What the context of `ProbeDocumentContextRoot` can name
    struct ProbeDocumentStats {
        BE_CLASS(ProbeDocumentStats)

        BE_REFLECT_FIELD int32_t power = 0;
        BE_REFLECT_FIELD int32_t speed = 0;
    };

    /// A root with a field of its own beside its factory list
    struct ProbeDocumentRoot {
        BE_CLASS(ProbeDocumentRoot)

        BE_REFLECT_FIELD int32_t limit = 3;
        BE_REFLECT_FIELD PoolString owner;
        BE_REFLECT_FIELD Vector<IntrusivePtr<ProbeDocumentItem>> items;
    };

    /// A root that declares the context its items' values read
    struct ProbeDocumentContextRoot {
        BE_CLASS(ProbeDocumentContextRoot)

        BE_REFLECT_FIELD ContextDecl context;
        BE_REFLECT_FIELD Vector<IntrusivePtr<ProbeDocumentItem>> items;
    };

    /// A part of a config whose fields are protected in different ways
    struct ProbeDocumentPart {
        BE_CLASS(ProbeDocumentPart)

        BE_REFLECT_FIELD int32_t shown = 1;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t fixed = 2;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) int32_t secret = 3;
    };

    /// A part with nothing protected, for a list of data
    struct ProbeDocumentSize {
        BE_CLASS(ProbeDocumentSize)

        BE_REFLECT_FIELD int32_t width = 1;
        BE_REFLECT_FIELD int32_t height = 2;
    };

    /// A root with no factory list: a protected field, an object that holds protected ones and lists of values and of objects
    struct ProbeDocumentGuarded {
        BE_CLASS(ProbeDocumentGuarded)

        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t locked = 1;
        BE_REFLECT_FIELD ProbeDocumentPart part;
        BE_REFLECT_FIELD Vector<ProbeDocumentPart> parts;
        BE_REFLECT_FIELD Vector<int32_t> marks;
        BE_REFLECT_FIELD Vector<ProbeDocumentSize> sizes;
    };

    /// A file whose hand-written reader takes `<list><row/></list>`, which `EditableConfig` names beside a list that it leaves as the reflected load writes it
    struct ProbeDocumentRows {
        BE_CLASS(ProbeDocumentRows)

        BE_REFLECT_FIELD int32_t limit = 3;
        BE_REFLECT_FIELD Vector<ProbeDocumentSize> list;
        BE_REFLECT_FIELD Vector<int32_t> marks;
    };

    /// A document whose type has a check that refuses a limit above 10, a floor below 0, a note and a negative mark (a reason may carry text of the file); the stem `DocChecked` opens as it in the
    /// program's registry
    struct ProbeDocumentChecked {
        BE_CLASS(ProbeDocumentChecked)

        BE_REFLECT_FIELD int32_t limit = 3;
        BE_REFLECT_FIELD int32_t floor = 1;
        BE_REFLECT_FIELD String note;
        BE_REFLECT_FIELD Vector<int32_t> marks;
    };

    inline Vector<String> RefuseCheckedDocument(const ProbeDocumentChecked& root) {
        Vector<String> reasons;
        if (root.limit > 10) {
            reasons.push_back(Format("limit {} is above 10", root.limit));
        }
        if (root.floor < 0) {
            reasons.push_back(Format("floor {} is below 0", root.floor));
        }
        if (!root.note.empty()) {
            reasons.push_back(Format("note refused: {}", root.note));
        }
        for (size_t i = 0; i < root.marks.size(); ++i) {
            if (root.marks[i] < 0) {
                reasons.push_back(Format("mark {} is negative", i));
            }
        }
        return reasons;
    }

    // Inline: every test file that includes this header shares the one registration
    inline const EditableConfig<ProbeDocumentChecked> kCheckedDocument{{.stem = "DocChecked"}};
    inline const ConfigCheck<ProbeDocumentChecked> kCheckedDocumentCheck{&RefuseCheckedDocument};

}  // namespace BECore::Tests
