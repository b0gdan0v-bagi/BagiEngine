#pragma once

#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class IComponent;
    class IRenderer;
    struct OriginShift;
    struct Ray3;

    /// A 3D shape that a system has for a component, as a pick meets it
    struct ScenePickShape {
        bool isSensor = false;  ///< it pushes nothing, so a pick ranks it below what is seen or solid
        Optional<float> enter;  ///< the parameter of the ray where it enters the shape; empty when it misses
    };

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
         * @brief The reflected object that scripts get by the name of its type (`self:sceneSystem`), empty for a system closed to them
         *
         * A system with `BE_CLASS` opens itself with `return TypedRef::Of(*this);`. The object is one that lives as long as the system.
         */
        virtual TypedRef GetScriptObject() {
            return {};
        }

        /**
         * @brief What the system shows over its scene: Scene::Draw() calls it after the draw list, with draws in scene units
         *
         * It only reads state: it must not change the tree or make a system.
         */
        virtual void DrawOverlay(IRenderer& /*renderer*/) {}

        /**
         * @brief The scene's origin is about to move by `shift` (`Scene/Origin/CLAUDE.md`): the nodes are still where they were
         *
         * For a system that compares what it last took from a node, which has to tell a write it has not taken yet from the move of the shift.
         */
        virtual void BeforeOriginShift(const OriginShift& /*shift*/) {}

        /**
         * @brief The scene's origin moved: every scene position lost `shift.offset`, and the transforms and components moved already
         *
         * Every system overrides it, with an empty body when it keeps no scene positions, and does not call this one, which logs an error: a system
         * nobody taught about shifts would be off by the offset without a word. It is not pure, so that a system of an app still compiles.
         */
        virtual void OnOriginShift(const OriginShift& shift);

        /// Gives @p visit every component the system may have a 3D shape of, so that a pick finds those that draw nothing. It must not change the tree
        virtual void VisitPickShapes(FunctionRef<void(const IComponent&)> /*visit*/) {}

        /**
         * @brief The 3D shape of @p component, placed where its node is now, against @p ray up to the parameter @p reach
         *
         * Empty when the system has no shape of it that takes part. Whether the component is shown is for the caller to ask. It changes nothing a game
         * can see, and allocates nothing while the component and its node stay as they were.
         */
        virtual Optional<ScenePickShape> FindPickShape(const IComponent& /*component*/, const Ray3& /*ray*/, float /*reach*/) {
            return {};
        }
    };

    /// The address names the type T among the systems of a scene. Not const: a linker may fold equal constants into one
    template <typename T>
    inline char kSceneSystemKey = 0;

}  // namespace BECore
