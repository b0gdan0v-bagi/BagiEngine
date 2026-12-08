#pragma once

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

}  // namespace BECore::Tests
