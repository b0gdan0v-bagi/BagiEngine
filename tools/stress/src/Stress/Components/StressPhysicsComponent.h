#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Stress/BallField.h>
#include <Stress/StressSettings.h>
#include <cstddef>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneFixedUpdateEvent;
    struct SceneUpdateEvent;
}  // namespace BECore::SceneEvents

namespace BECore::Stress {

    class StressGame;

    /**
     * @brief The scene `StressPhysics`: `StressState::GetCount()` balls on child nodes of this node, in the box of the sibling node `Box`
     *
     * A change of `StressState::Version()` removes every ball and lays all anew, since their size follows the count (BallField), and sets the
     * scale of the physics world on this node to it. That happens ahead of the step of the world, so the threads the flag asks for are those
     * the world is built with. In the shaken mode the balls never sleep and each fixed step moves the box. Does nothing while the game is not
     * the active `StressGame`.
     */
    class StressPhysicsComponent : public IComponent {
        BE_CLASS(StressPhysicsComponent, CATEGORY = logic)
    public:
        StressPhysicsComponent() = default;
        ~StressPhysicsComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// The balls made so far (a test counts them)
        size_t GetBallCount() const {
            return _balls.size();
        }

    private:
        struct Ball {
            IntrusivePtr<SceneNode> node;
            IntrusivePtr<SpriteRendererComponent> sprite;  // on the child of the node
        };

        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event);
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void OnApplicationCleanUp();

        /// Lays the box anew when the state moved
        void RebuildIfStale(const StressGame& game);
        void Rebuild(uint32_t count, const StressSettings& settings);
        /// Finds the node `Box` once and remembers where it was authored
        void FindBox();
        /// The one texture of every ball, made at the first call that has a renderer
        void EnsureTexture();
        void MakeBall(Ball& ball, Vec2 centre, const StressSettings& settings);
        /// Gives the box the velocity that takes it along its shake in the coming step of @p deltaTime
        void Shake(float deltaTime);

        Vector<Ball> _balls;
        IntrusivePtr<ITexture> _texture;
        IntrusivePtr<TransformComponent> _boxTransform;
        IntrusivePtr<RigidBodyComponent> _boxBody;
        Vec2 _boxRest;
        BallField _field;
        uint64_t _builtVersion = 0;  // the StressState version the balls were laid for; 0 is never a version
        uint64_t _builtAtStep = 0;   // PhysicsWorld2D::GetStepCount() when they were laid
        bool _textureFailed = false;
        bool _cleanedUp = false;
    };

}  // namespace BECore::Stress
