#pragma once

namespace BECore {

    class IRenderer;

    /**
     * @brief The base of the state a module keeps per scene, such as a world its components register in
     *
     * A scene makes one per type on the first Scene::GetOrMakeSystem<T>(), with `T(Scene&)`, and owns it. It dies with the scene, once every
     * component of the tree was told IComponent::OnDetached(), so a component may use it there; the one made last dies first, so a system may use
     * one it asked for in its constructor until its own end.
     */
    class SceneSystem {
    public:
        SceneSystem() = default;
        virtual ~SceneSystem() = default;

        SceneSystem(const SceneSystem&) = delete;
        SceneSystem& operator=(const SceneSystem&) = delete;

        /**
         * @brief What the system shows over its scene: Scene::Draw() calls it after the draw list, with draws in scene units
         *
         * It only reads state: it must not change the tree or make a system.
         */
        virtual void DrawOverlay(IRenderer& /*renderer*/) {}
    };

    /// The address names the type T among the systems of a scene. Not const: a linker may fold equal constants into one
    template <typename T>
    inline char kSceneSystemKey = 0;

}  // namespace BECore
