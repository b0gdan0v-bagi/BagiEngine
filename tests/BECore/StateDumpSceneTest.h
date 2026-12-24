#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}  // namespace BECore::SceneEvents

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
        /// OnAttached takes the top-level node of this name out of the scene, which then takes no child
        BE_REFLECT_FIELD PoolString removes;
        /// Code may hold it outside its range, as it may any field
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float share = 0.0f;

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

    /// Makes @c shots children of its node in its updates and takes them back after a load, which it can by keeping in a run state how many there are
    class DumpSpawnerTestComponent : public IComponent {
        BE_CLASS(DumpSpawnerTestComponent)
    public:
        DumpSpawnerTestComponent() = default;
        ~DumpSpawnerTestComponent() override = default;

        BE_REFLECT_FIELD int32_t shots = 0;

        Vector<IntrusivePtr<SceneNode>> made;
        /// Held outside reflected fields
        int32_t charges = 0;
        /// Says in its run state that it holds something no dump can
        bool holdsAHandle = false;

        void OnAttached() override;
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        void ApplyRunState(const IComponent& dumped) override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        int32_t _dumpedShots = 0;
    };

}  // namespace BECore::Tests
