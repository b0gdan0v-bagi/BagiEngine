#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIColor.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::Tests {

    // Reflected test data of ComponentEditStateTest; the .gen.hpp is included in its .cpp only

    CORE_ENUM(EditProbeMode, uint8_t, Slow, Fast)

    struct EditProbeInner {
        BE_CLASS(EditProbeInner)

        BE_REFLECT_FIELD int32_t count = 2;
        BE_REFLECT_FIELD String note;
    };

    /// An object a component holds through a pointer
    struct EditProbeItem : RefCounted {
        BE_CLASS(EditProbeItem)

        BE_REFLECT_FIELD int32_t id = 0;
    };

    /// A field of each kind a captured state has to bring back
    class EditProbeComponent : public IComponent {
        BE_CLASS(EditProbeComponent)
    public:
        EditProbeComponent() = default;
        ~EditProbeComponent() override = default;

        BE_REFLECT_FIELD int64_t number = -5;
        BE_REFLECT_FIELD float speed = 0.1f;
        BE_REFLECT_FIELD String title{"probe"};
        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD EditProbeMode mode = EditProbeMode::Slow;
        BE_REFLECT_FIELD UIColor tint{1, 2, 3, 4};
        BE_REFLECT_FIELD Vector<int32_t> values{3, 4};
        BE_REFLECT_FIELD Optional<int32_t> unset;
        BE_REFLECT_FIELD Optional<int32_t> set = 7;
        BE_REFLECT_FIELD EditProbeInner inner;
        BE_REFLECT_FIELD Vector<IntrusivePtr<EditProbeItem>> items;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) int32_t secret = 1;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t serial = 1;

        /// What `OnPropertyWritten` was called for, and what the component held at each call
        Vector<String> written;
        Vector<String> heldAtWrite;
        int32_t enabledChanges = 0;

        /// Fields from both ends of the declaration and the flag, in one line
        [[nodiscard]] String Held() const;

        void OnPropertyWritten(StringView field) override;

        bool HasOnDraw() const override {
            return false;
        }

    protected:
        void OnEnabledChanged() override {
            ++enabledChanges;
        }
    };

}  // namespace BECore::Tests
