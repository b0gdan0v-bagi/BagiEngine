#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/SkeletonComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/InputEvents.h>
#include <Events/SkeletonEvents.h>
#include <cstdint>

namespace BECore::Tests {

    /*
     * The page "a 2D skeleton" of the guide for people (`docs/guide/skeleton.md`) excerpts the code below, which answers the knight of
     * `docs/guide/examples/skeleton/config/SceneConfig.xml`. It is here and not in the page so that it is compiled and run:
     * `GuideSkeletonExampleTest` puts the component on that node. The class names are used by this example only, because the reflection
     * registry refuses two classes of one name.
     */
    namespace GuideSkeletonExample {

        /// The names that the scene file and the skeleton give: the C++ meets them only in these words
        struct GuidePuppetNames {
            static constexpr auto click = "PuppetClick"_intern;
            static constexpr auto step = "step"_intern;
            static constexpr auto walk = "walk"_intern;
            static constexpr auto idle = "idle"_intern;
        };

        /// Stands next to the SkeletonComponent of a puppet: a click sends it walking or stops it again, and its steps are counted
        class GuidePuppetComponent : public IComponent {
            BE_CLASS(GuidePuppetComponent)
        public:
            static constexpr float kFadeSeconds = 0.3f;

            bool HasOnDraw() const override {
                return false;
            }

            void OnAttached() override {
                SubscribeInScene<InputEvents::ActionEvent, &GuidePuppetComponent::OnAction>(this);
                SubscribeInScene<SkeletonEvents::SkeletonClipEventFired, &GuidePuppetComponent::OnClipEvent>(this);
            }

            [[nodiscard]] uint32_t GetSteps() const {
                return _steps;
            }

        private:
            void OnAction(const InputEvents::ActionEvent& e) {
                if (e.action != GuidePuppetNames::click) {
                    return;
                }
                if (const auto skeleton = GetNode().GetComponent<SkeletonComponent>()) {
                    const bool walks = skeleton->_clip == GuidePuppetNames::walk;
                    skeleton->Play(walks ? PoolString(GuidePuppetNames::idle) : PoolString(GuidePuppetNames::walk), {.fade = kFadeSeconds});
                }
            }

            void OnClipEvent(const SkeletonEvents::SkeletonClipEventFired& e) {
                // Every skeleton of the scene sends this event, so look at whose it is
                if (e.node == &GetNode() && e.event == GuidePuppetNames::step) {
                    ++_steps;  // a game would play the sound of a foot here
                }
            }

            uint32_t _steps = 0;
        };

    }  // namespace GuideSkeletonExample

}  // namespace BECore::Tests
