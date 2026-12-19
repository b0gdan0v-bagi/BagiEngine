#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore::Tests {

    // Reflected test data of the `scene_put` tests; the .gen.hpp is included in SceneControlPutTest.cpp only

    /// A node subclass with fields of its own, which only a new node takes
    class PutProbeNode : public SceneNode {
        BE_CLASS(PutProbeNode)
    public:
        BE_REFLECT_FIELD int32_t score = 0;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t stamp = 1;
    };

    /// Containers whose entries and alternative come and go: field changes like any other
    class PutShapesComponent : public IComponent {
        BE_CLASS(PutShapesComponent)
    public:
        BE_REFLECT_FIELD HashMap<String, int32_t> table;
        BE_REFLECT_FIELD Optional<int32_t> maybe;
        BE_REFLECT_FIELD Variant<Vec2, Vector<int32_t>> shape;

        bool HasOnDraw() const override {
            return false;
        }
    };

    struct PutProbePart {
        BE_CLASS(PutProbePart)

        BE_REFLECT_FIELD int32_t open = 1;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t locked = 2;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) int32_t sealed = 3;
    };

    /// The fields whose writes have rules of their own
    class PutProbeComponent : public IComponent {
        BE_CLASS(PutProbeComponent)
    public:
        PutProbeComponent() = default;
        ~PutProbeComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 100)) int32_t level = 5;
        BE_REFLECT_FIELD String label{"probe"};
        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD Vector<int32_t> values{3, 4};
        BE_REFLECT_FIELD PutProbePart part;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t serial = 1;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) int32_t secret = 1;

        /// What `OnPropertyWritten` was called for
        Vector<String> written;
        /// Runs at each of those calls
        MoveOnlyFunction<void()> onWritten;
        int32_t enabledChanges = 0;

        void OnPropertyWritten(StringView field) override {
            written.emplace_back(field.data(), field.size());
            if (onWritten) {
                onWritten();
            }
        }

        bool HasOnDraw() const override {
            return false;
        }

    protected:
        void OnEnabledChanged() override {
            ++enabledChanges;
        }
    };

}  // namespace BECore::Tests
