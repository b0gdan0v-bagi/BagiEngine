#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::Tests {

    /// Makes @c count children of its node in OnAttached and keeps pointers to them; each has a transform and a maker that makes nothing
    class DumpMakerTestComponent : public IComponent {
        BE_CLASS(DumpMakerTestComponent)
    public:
        DumpMakerTestComponent() = default;
        ~DumpMakerTestComponent() override = default;

        BE_REFLECT_FIELD int32_t count = 0;
        /// Kept out of a scene file, as a field a component computes
        BE_REFLECT_FIELD int32_t hits = 0;

        Vector<IntrusivePtr<SceneNode>> parts;
        Vector<String> written;

        bool IsFieldSaved(StringView field) const override {
            return field != "hits";
        }
        void OnAttached() override;
        void OnPropertyWritten(StringView field) override {
            written.emplace_back(field.data(), field.size());
        }
    };

}  // namespace BECore::Tests
