#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/PointerTargetComponent.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <EASTL/utility.h>
#include <cstdint>

namespace BECore::InputEvents {
    struct ActionEvent;
}  // namespace BECore::InputEvents

namespace BECore::Demo {

    /**
     * @brief Pours balls into the field that is the box of its node: a portion at a left press on it, and one near the top at DemoPhysicsNames::portionAction
     *
     * The balls drop one at a time on the fixed steps, each a child of the node made from the node file DemoPhysicsNames::ballPrefab, so no Save writes
     * them; past `maxBalls` the oldest goes. A press or an action while balls still wait adds a portion, and what waits drops at the latest place asked.
     * Every ball starts at whole units of the field: where it starts must be the same bits on every platform, and this module is compiled with
     * floating-point contraction (Physics/CLAUDE.md, "Determinism").
     */
    class DemoPhysicsFieldComponent : public PointerTargetComponent {
        BE_CLASS(DemoPhysicsFieldComponent, ICON = circle - dot, CATEGORY = logic)
    public:
        DemoPhysicsFieldComponent() = default;
        ~DemoPhysicsFieldComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("Balls of one press")) int32_t _portion = 20;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("Most balls in the field; the oldest goes")) int32_t _maxBalls = 200;

        /// Replaces the loader of the ball's node file, which reads it through the FileSystem by default; before the first ball is made
        void UseNodeLoader(NodeFileLoader loader) {
            _loader = eastl::move(loader);
        }

    protected:
        void OnTargetAttached() override;
        bool OnPointerPress(const PointerEvent& event) override;

    private:
        void OnAction(const InputEvents::ActionEvent& e);
        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& e);
        /// Asks for a portion at @p point of the node's box
        void Pour(Vec2 point);
        void DropBall();
        void RemoveOverCap();

        NodeFileLoader _loader;
        Vec2 _point;
        int32_t _waiting = 0;    // balls asked for and not dropped yet
        int32_t _poured = 0;     // balls dropped since none waited: picks the place of the next one about the point
        int32_t _stepsLeft = 0;  // fixed steps before the next ball may drop
    };

}  // namespace BECore::Demo
