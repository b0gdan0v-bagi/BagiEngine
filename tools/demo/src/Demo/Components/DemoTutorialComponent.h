#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialHost.h>
#include <BECore/Tutorial/TutorialProgress.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>
#include <Events/EventBase.h>

namespace BECore {

    class SceneNode;

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

}  // namespace BECore

namespace BECore::Demo {

    /// What the conditions and the texts of the demo's tour read: the level `view` of config/DemoTutorial.xml
    struct DemoTutorialView {
        BE_CLASS(DemoTutorialView)

        /// The tweens run
        BE_REFLECT_FIELD bool animate = true;
        /// The particles a second of the looping emitter
        BE_REFLECT_FIELD float emission = 0.0f;
    };

    /// The demo was asked for a burst. An event of its own: a step waits for a type of event and reads none of its fields, so it cannot tell one action from another
    struct DemoBurstEvent : EventBase<DemoBurstEvent> {
        BE_EVENT(DemoBurstEvent)
    };

    /**
     * @brief The game side of the demo's tour (config/DemoTutorial.xml): the host of its tutorial and the owner of the library, the progress and the runner
     *
     * The runner is attached to the engine, so `TutorialOverlayComponent` shows it and the control methods `tutorial_*` drive it. The command line switch
     * `DemoNames::tutorialFlag` starts the tour at the first update. The demo saves nothing: the progress lives as long as this component. A file the
     * loader refuses leaves the demo without a tutorial.
     */
    class DemoTutorialComponent : public IComponent, public ITutorialHost {
        BE_CLASS(DemoTutorialComponent, ICON = info)
    public:
        // The spray of the fountain of the shipped scene, in scene units
        static constexpr float kSprayWidth = 200.0f;
        static constexpr float kSprayHeight = 150.0f;

        DemoTutorialComponent() = default;
        ~DemoTutorialComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The scene node path of the looping emitter: the tour tells its rate and points at what it throws")) String _fountainNode;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The width of the rect the tour calls fountain, centred over the emitter")) float _sprayWidth = kSprayWidth;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The height of that rect, upwards from the emitter")) float _sprayHeight = kSprayHeight;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// Runs the tutorials of @p library from now on, in the place of what was read from the config; the progress stays. For a test, whose environment does not mount the demo's configs
        void Use(TutorialLibrary library);

        [[nodiscard]] const Context* GetTutorialContext() override;
        [[nodiscard]] bool HasTutorialSituation(PoolString name) const override;
        [[nodiscard]] bool PrepareTutorialSituation(PoolString name, StringView argument) override;
        [[nodiscard]] Optional<Rect> GetTutorialRect(PoolString name) override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void OnAction(const InputEvents::ActionEvent& event);
        /// The node at `_fountainNode`, null when none is there or this component left its scene
        [[nodiscard]] SceneNode* FindFountain();

        DemoTutorialView _view;
        // On the heap and never moved once made: the context and the runner point into it
        UniquePtr<TutorialLibrary> _library;
        Optional<Context> _context;
        TutorialProgress _progress;
        UniquePtr<TutorialRunner> _runner;  // after what it borrows
        String _pathScratch;                // for the node path, kept so that a frame allocates nothing
        bool _startPending = false;
    };

}  // namespace BECore::Demo
