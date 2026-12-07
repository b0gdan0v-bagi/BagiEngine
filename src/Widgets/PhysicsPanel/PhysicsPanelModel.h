#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    struct PhysicsSimulationReport;

    /// What `PhysicsPanel.xml` binds to
    struct PhysicsPanelView {
        BE_CLASS(PhysicsPanelView)

        /// False while the editor is attached to another program: then the panel says nothing of the physics of this one
        BE_REFLECT_FIELD bool local = true;
        BE_REFLECT_FIELD bool paused = false;
        BE_REFLECT_FIELD bool canStep = false;
        BE_REFLECT_FIELD bool hasWorld = false;  ///< the active scene has a built world: the numbers are its
        BE_REFLECT_FIELD bool noWorld = false;   ///< local, and there is none
        BE_REFLECT_FIELD String bodies;
        BE_REFLECT_FIELD String awakeBodies;
        BE_REFLECT_FIELD String contacts;
        BE_REFLECT_FIELD String stepTime;
    };

    /**
     * @brief The model of the Physics panel asset: the numbers of the active scene's physics world, its pause and the single step
     *
     * Commands: `physics.pause` flips the switch of `PhysicsSimulation`, with or without a world; `physics.step` asks for one step, which is done at the
     * next `RenderEvents::NewFrameEvent` and not inside the command: it delivers the contacts, whose handlers may change the scene the widgets are over.
     * A Stop drops the request. Neither does anything in remote mode. The texts are made again only when their numbers moved, the step time of a running
     * world only a few times a second, so a steady frame allocates nothing.
     *
     * The model resumes the physics when it dies: the Game mode has no widgets of the editor, so nothing there could.
     */
    class PhysicsPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(PhysicsPanelModel)
    public:
        PhysicsPanelModel() = default;
        ~PhysicsPanelModel() override;

        [[nodiscard]] TypedRef GetObject() override;
        void Initialize() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const PhysicsPanelView& GetView() const {
            return _view;
        }

    private:
        using Clock = std::chrono::steady_clock;

        void ShowNumbers(const PhysicsSimulationReport& report);
        void OnNewFrame();
        void OnScenesWillRestore();

        PhysicsPanelView _view;
        Clock::time_point _stepTimeShownAt;
        // The numbers the texts were made from, negative for none
        int32_t _bodies = -1;
        int32_t _awakeBodies = -1;
        int32_t _contacts = -1;
        float _stepMs = -1.0f;
        bool _stepRequested = false;
    };

}  // namespace BECore
