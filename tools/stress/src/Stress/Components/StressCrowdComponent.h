#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <Stress/StressSettings.h>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    /**
     * @brief The scene `StressCrowd`: `StressState::GetCount()` animated characters (`CrowdField`), each a child node with a
     * TransformComponent, a ModelRendererComponent and an AnimatorComponent, so the load is what a game would pay for them.
     *
     * Nodes are made and removed only when `StressState::Version()` moved. Camera, light and floor are the scene file's; the light loses its
     * shadow under `--stress-no-shadow`, and the scene's 3D passes draw what is out of view too under `--stress-no-culling`; its camera gets the
     * steps of `--stress-post` (StressPost.h) and its 3D system the view. Does nothing without a stress context (`FindStressContext`).
     */
    class StressCrowdComponent : public IComponent {
        BE_CLASS(StressCrowdComponent, CATEGORY = animation)
    public:
        static constexpr auto defaultModel = "assets/models/crowd_figure.glb"_intern;
        /// The same figure with lower levels of detail, shown under `--stress-lod`
        static constexpr auto lodModel = "assets/models/crowd_figure_lod.glb"_intern;
        /// The colour table of `--stress-post=lut`, a strip of tools/stress/assets/make_stress_lut.py
        static constexpr auto gradeLut = "assets/textures/stress_grade_lut.png"_intern;

        StressCrowdComponent() = default;
        ~StressCrowdComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// The files the characters show, without and with `--stress-lod`, for a test that has not the app's content mounted; before the first update
        void SetModelSources(PoolString model, PoolString withLevels) {
            _model = model;
            _lodModel = withLevels;
        }

        /// The file the camera's colour table is read from, for a test that has not the app's content mounted; before the first update
        void SetLutSource(PoolString lut) {
            _lut = lut;
        }

    private:
        struct Character {
            IntrusivePtr<SceneNode> node;
            IntrusivePtr<TransformComponent> transform;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void Rebuild(uint32_t count);
        void Spawn(uint32_t index, uint32_t count);
        void DropShadow();
        void DropCulling();
        void ApplyPost(const StressPost& post);

        Vector<Character> _characters;
        PoolString _model = defaultModel;  // what every character shows, settled at the first update
        PoolString _lodModel = lodModel;
        PoolString _lut = gradeLut;
        uint64_t _builtVersion = 0;  // the StressState version the crowd was last brought to; 0 is never a version
    };

}  // namespace BECore::Stress
