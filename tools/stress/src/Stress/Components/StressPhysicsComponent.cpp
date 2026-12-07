#include "StressPhysicsComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/ApplicationEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/StressPhysicsComponent.gen.hpp>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/PhysicsWorld2D.h>
#include <Stress/StressGame.h>

namespace BECore::Stress {

    namespace {

        /// Two balls that close faster than this are a hit, in metres per second: the same of the pile at every scale of the world
        constexpr float kHitSpeedMetres = 1.0f;

        struct NodeNames {
            static constexpr auto box = "Box"_intern;
            static constexpr auto ball = "Ball"_intern;
            static constexpr auto picture = "Picture"_intern;  // the child of a ball that draws it
        };

    }  // namespace

    void StressPhysicsComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &StressPhysicsComponent::OnFixedUpdate>(this);
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressPhysicsComponent::OnUpdate>(this);
        // Subscribed after the renderer's own handler, so it runs before the renderer destroys its device
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &StressPhysicsComponent::OnApplicationCleanUp>(this);
    }

    void StressPhysicsComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event) {
        const StressGame* game = StressGame::GetActive();
        if (game == nullptr || _cleanedUp) {
            return;
        }
        RebuildIfStale(*game);
        if (game->GetSettings().load.physicsMode == StressPhysicsMode::Shaken) {
            Shake(event.deltaTime);
        }
    }

    void StressPhysicsComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        // A frame without a fixed step shows a changed count too
        if (const StressGame* game = StressGame::GetActive(); game != nullptr && !_cleanedUp) {
            RebuildIfStale(*game);
        }
    }

    void StressPhysicsComponent::RebuildIfStale(const StressGame& game) {
        const StressState& state = game.GetState();
        if (state.Version() != _builtVersion) {
            _builtVersion = state.Version();
            Rebuild(state.GetCount(), game.GetSettings());
        }
    }

    void StressPhysicsComponent::Rebuild(uint32_t count, const StressSettings& settings) {
        FindBox();
        EnsureTexture();

        // From the tail, where a node is found at once
        while (!_balls.empty()) {
            GetNode().RemoveChild(_balls.back().node.Get());
            _balls.pop_back();
        }

        _field = BallField(count, FieldView{GetScene().GetViewWidth(), GetScene().GetViewHeight()});
        if (const auto world = GetNode().GetComponent<PhysicsWorld2DComponent>()) {
            world->SetUnitsPerMeter(_field.GetUnitsPerMeter());
            world->SetHitSpeedThreshold(kHitSpeedMetres * _field.GetUnitsPerMeter());
        }
        if (PhysicsWorld2D* const physics = GetScene().FindSystem<PhysicsWorld2D>()) {
            physics->SetThreadCount(settings.load.physicsThreads);
            _builtAtStep = physics->GetStepCount();
        }
        if (_boxBody) {
            _boxTransform->SetPosition2D(_boxRest);
            _boxBody->SetLinearVelocity({});
        }

        _balls.resize(count);
        for (uint32_t i = 0; i < count; ++i) {
            MakeBall(_balls[i], _field.PlaceOf(i), settings);
        }
    }

    void StressPhysicsComponent::FindBox() {
        const SceneNode* const parent = GetNode().GetParent();
        if (_boxBody || parent == nullptr) {
            return;
        }
        for (const IntrusivePtr<SceneNode>& node : parent->GetChildren()) {
            if (node->GetName() == NodeNames::box) {
                _boxTransform = node->GetComponent<TransformComponent>();
                _boxBody = _boxTransform ? node->GetComponent<RigidBodyComponent>() : IntrusivePtr<RigidBodyComponent>();
                if (_boxBody) {
                    _boxRest = _boxTransform->GetPosition2D();
                }
                return;
            }
        }
    }

    void StressPhysicsComponent::EnsureTexture() {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (_texture || _textureFailed || !renderer) {
            return;
        }
        const Vector<uint8_t> pixels = MakeBallPixels(kBallTextureSide);
        _texture = renderer->CreateTexture(pixels.data(), kBallTextureSide, kBallTextureSide);
        if (!_texture) {
            // The balls are simulated all the same, so a measurement still ends
            LOG_ERROR("StressPhysicsComponent: the renderer did not make the texture of a ball; the balls are not seen");
            _textureFailed = true;
        }
    }

    void StressPhysicsComponent::MakeBall(Ball& ball, Vec2 centre, const StressSettings& settings) {
        const float radius = _field.GetRadius();
        ball.node = GetNode().AddChild(NodeNames::ball);
        // No rect: the position is the centre of the body, and the picture turns about it
        IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
        transform->SetPosition2D(centre);
        ball.node->AddComponent(std::move(transform));
        IntrusivePtr<RigidBodyComponent> body = New<RigidBodyComponent>();
        body->SetSleepAllowed(settings.load.physicsMode != StressPhysicsMode::Shaken);
        ball.node->AddComponent(std::move(body));
        IntrusivePtr<SphereColliderComponent> sphere = New<SphereColliderComponent>();
        sphere->SetRadius(radius);
        ball.node->AddComponent(std::move(sphere));

        // On a child: a node keeps three components without a heap block
        const IntrusivePtr<SceneNode> picture = ball.node->AddChild(NodeNames::picture);
        AddNodeBox(*picture, {-radius, -radius, 2.0f * radius, 2.0f * radius});
        ball.sprite = New<SpriteRendererComponent>();
        picture->AddComponent(ball.sprite);
        ball.sprite->SetTexture(_texture);
    }

    void StressPhysicsComponent::Shake(float deltaTime) {
        const PhysicsWorld2D* const physics = GetScene().FindSystem<PhysicsWorld2D>();
        if (!_boxBody || physics == nullptr || !(deltaTime > 0.0f)) {
            return;
        }
        // To the place and not by a speed of the path alone, so the rounding of the steps never adds up
        const Vec2 target = _boxRest + ShakeOffset(physics->GetStepCount() - _builtAtStep + 1, _field.GetRadius());
        const Vec2 velocity = (target - _boxTransform->GetPosition2D()) * (1.0f / deltaTime);
        _boxBody->SetLinearVelocity({velocity.x, velocity.y, 0.0f});
    }

    void StressPhysicsComponent::OnApplicationCleanUp() {
        if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
            renderer->WaitIdle();
        }
        for (Ball& ball : _balls) {
            ball.sprite->SetTexture({});
        }
        _texture.Reset();
        _cleanedUp = true;
    }

}  // namespace BECore::Stress
