#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <Events/AnimationEvents.h>
#include <Events/InputEvents.h>
#include <cstdint>

namespace BECore::Tests {

    /*
     * The page "an animated 3D model" of the guide for people (`docs/guide/animated-model.md`) excerpts the code below, which answers the figure of
     * `docs/guide/examples/model/config/SceneConfig.xml`. It is here and not in the page so that it is compiled and run: `GuideModelExampleTest`
     * puts the component on that figure. The class names are used by this example only, because the reflection registry refuses two classes of
     * one name.
     */
    namespace GuideModelExample {

        /// The names that the scene file and the model give: the C++ meets them only in these words
        struct GuideFigureNames {
            static constexpr auto click = "FigureClick"_intern;
            static constexpr auto step = "step"_intern;
            static constexpr auto walk = "walk"_intern;
            static constexpr auto idle = "idle"_intern;
        };

        /// Stands next to the AnimatorComponent of a figure: a click on the figure stops it or sends it walking again, and its steps are counted
        class GuideFigureComponent : public IComponent {
            BE_CLASS(GuideFigureComponent)
        public:
            static constexpr float kFadeSeconds = 0.3f;

            bool HasOnDraw() const override {
                return false;
            }

            void OnAttached() override {
                SubscribeInScene<InputEvents::ActionEvent, &GuideFigureComponent::OnAction>(this);
                SubscribeInScene<AnimationEvents::AnimationClipEvent, &GuideFigureComponent::OnClipEvent>(this);
            }

            [[nodiscard]] uint32_t GetSteps() const {
                return _steps;
            }

        private:
            void OnAction(const InputEvents::ActionEvent& e) {
                if (e.action != GuideFigureNames::click) {
                    return;
                }
                if (const auto animator = GetNode().GetComponent<AnimatorComponent>()) {
                    const bool walks = animator->_clip == GuideFigureNames::walk;
                    animator->Play(walks ? PoolString(GuideFigureNames::idle) : PoolString(GuideFigureNames::walk), {.fade = kFadeSeconds});
                }
            }

            void OnClipEvent(const AnimationEvents::AnimationClipEvent& e) {
                // Every animator of the scene sends this event, so look at whose it is
                if (e.node == &GetNode() && e.event == GuideFigureNames::step) {
                    ++_steps;  // a game would play the sound of a foot here
                }
            }

            uint32_t _steps = 0;
        };

    }  // namespace GuideModelExample

}  // namespace BECore::Tests
