#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

}  // namespace BECore

namespace BECore::Demo {

    /**
     * @brief `assets/scripts/demo_gem.luau` in C++, the worked example of a port (.claude/skills/script-port/SKILL.md): the node hops a step up on each
     * `DemoBurst` and comes home after the third
     *
     * The shipped scene runs the script; ctest `BagiDemoEquivalence.gem` puts this component in its place and holds the two to the same transform, so a
     * change of one is made in both. As a script does, it takes its home at its first update and hears no action before that. What a script's `save` and
     * `restore` carry over a reload of its file has no counterpart here.
     */
    class DemoGemHopComponent : public IComponent {
        BE_CLASS(DemoGemHopComponent, ICON = arrow - up)
    public:
        DemoGemHopComponent() = default;
        ~DemoGemHopComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("How far one Burst moves the node up, in scene units")) float _rise = 24.0f;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);
        void OnAction(const InputEvents::ActionEvent& e);

        /// The `y` of the transform at the first update; none before it
        Optional<float> _home;
        int32_t _hops = 0;
    };

}  // namespace BECore::Demo
