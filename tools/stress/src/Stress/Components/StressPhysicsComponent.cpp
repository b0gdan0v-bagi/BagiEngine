#include "StressPhysicsComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <Events/ApplicationEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/StressPhysicsComponent.gen.hpp>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsWorld2D.h>
#include <Stress/StressContext.h>

namespace BECore::Stress {

    namespace {

        /// Two balls that close faster than this are a hit, in metres per second: the same of the pile at every scale of the world
        constexpr float kHitSpeedMetres = 1.0f;
        constexpr Color kShelfColor{70, 82, 120, 255};

        struct NodeNames {
            static constexpr auto box = "Box"_intern;
            static constexpr auto ball = "Ball"_intern;
            static constexpr auto picture = "Picture"_intern;  // the child of a ball that draws it
            static constexpr auto shelf = "Shelf"_intern;
        };

    }  // namespace

    void StressPhysicsComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &StressPhysicsComponent::OnFixedUpdate>(this);
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressPhysicsComponent::OnUpdate>(this);
        // Subscribed after the renderer's own handler, so it runs before the renderer destroys its device
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &StressPhysicsComponent::OnApplicationCleanUp>(this);
    }

    void StressPhysicsComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event) {
        StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr || _cleanedUp) {
            return;
        }
        RebuildIfStale(*context);
        MarkWhenReady(*context);
        const StressSettings& settings = context->GetSettings();
        // Not before: balls that come and go would keep the pile from settling
        if (settings.load.churn > 0 && context->IsReadyToMeasure()) {
            Churn(settings);
        }
        if (settings.load.physicsMode == StressPhysicsMode::Shaken) {
            Shake(event.deltaTime);
        }
    }

    void StressPhysicsComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        // A frame without a fixed step shows a changed count too
        if (const StressContext* const context = FindStressContext(GetScene()); context != nullptr && !_cleanedUp) {
            RebuildIfStale(*context);
        }
    }

    void StressPhysicsComponent::RebuildIfStale(const StressContext& context) {
        const StressState& state = context.GetState();
        if (state.Version() != _builtVersion) {
            _builtVersion = state.Version();
            Rebuild(state.GetCount(), context.GetSettings());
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
        while (!_shelves.empty()) {
            GetNode().RemoveChild(_shelves.back().Get());
            _shelves.pop_back();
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

        if (settings.load.physicsMode == StressPhysicsMode::Settled) {
            MakeShelves(count);
        }
        _balls.resize(count);
        for (uint32_t i = 0; i < count; ++i) {
            MakeBall(_balls[i], _field.PlaceOf(i, settings.load.physicsMode), settings);
        }
    }

    void StressPhysicsComponent::MakeShelves(uint32_t count) {
        const uint32_t shelves = _field.GetShelfCount(count);
        _shelves.reserve(shelves);
        for (uint32_t level = 0; level < shelves; ++level) {
            const IntrusivePtr<SceneNode> shelf = GetNode().AddChild(NodeNames::shelf);
            AddNodeBox(*shelf, _field.GetShelf(level));
            IntrusivePtr<QuadRendererComponent> quad = New<QuadRendererComponent>();
            quad->_color = kShelfColor;
            shelf->AddComponent(std::move(quad));
            // No body of its own: a shape of the static one of this node, which links no islands
            shelf->AddComponent(New<BoxColliderComponent>());
            _shelves.push_back(shelf);
        }
    }

    void StressPhysicsComponent::MarkWhenReady(StressContext& context) const {
        const PhysicsWorld2D* const physics = GetScene().FindSystem<PhysicsWorld2D>();
        if (context.IsReadyToMeasure() || physics == nullptr) {
            return;
        }
        const uint64_t stepped = physics->GetStepCount() - _builtAtStep;
        // Without a step since the balls were laid, the world does not hold them yet
        const bool ready = context.GetSettings().load.physicsMode == StressPhysicsMode::Shaken
                               ? stepped >= kShakenReadySteps
                               : stepped >= kSettledReadySteps || (stepped > 0 && PhysicsSimulation::GetInstance().MakeReport().awakeBodies == 0);
        if (ready) {
            context.SetReadyToMeasure(_builtVersion);
        }
    }

    void StressPhysicsComponent::Churn(const StressSettings& settings) {
        const size_t replaced = eastl::min<size_t>(settings.load.churn, _balls.size());
        for (size_t i = 0; i < replaced; ++i) {
            Ball& ball = _balls[i];
            ball.respawn = ball.node->FindTransform()->GetPosition2D();
            GetNode().RemoveChild(ball.node.Get());
            ball.node.Reset();
            ball.sprite.Reset();
        }
        // After every removal, so that the pools hand the same blocks out again
        for (size_t i = 0; i < replaced; ++i) {
            MakeBall(_balls[i], _balls[i].respawn, settings);
        }
        eastl::rotate(_balls.begin(), _balls.begin() + static_cast<ptrdiff_t>(replaced), _balls.end());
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
