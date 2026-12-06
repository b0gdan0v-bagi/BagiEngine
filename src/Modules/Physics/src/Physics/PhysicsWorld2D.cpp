#include "PhysicsWorld2D.h"

#include <BECore/Application/ApplicationConfig.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <TaskSystem/TaskManager.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        b2BodyType ToBox2d(RigidBodyType type) {
            switch (type) {
                case RigidBodyType::Static:
                    return b2_staticBody;
                case RigidBodyType::Kinematic:
                    return b2_kinematicBody;
                case RigidBodyType::Dynamic:
                    break;
            }
            return b2_dynamicBody;
        }

        b2Vec2 ToGravity(const Vec3& gravity) {
            return {gravity.x, gravity.y};
        }

        RigidBodyComponent* FindBodyComponent(const SceneNode& node) {
            for (const auto& component : node.GetComponents()) {
                if (RigidBodyComponent* const body = component->Cast<RigidBodyComponent>()) {
                    return body;
                }
            }
            return nullptr;
        }

        /// The threads a new world asks for: @p requested, else the setting `physicsThreads`, else those of @p pool and the one that steps
        int32_t WorldThreads(uint32_t requested, const ThreadPool* pool) {
            if (requested == 0) {
                requested = LoadApplicationConfig().config._physicsThreads;
            }
            if (requested == 0) {
                requested = pool != nullptr ? static_cast<uint32_t>(pool->GetThreadCount()) + 1 : 1;
            }
            return static_cast<int32_t>(eastl::min(requested, static_cast<uint32_t>(B2_MAX_WORKERS)));
        }

        /// A number for each component below @p node, in tree order: a node's own, then its children's
        void NumberComponents(const SceneNode& node, HashMap<const IComponent*, uint32_t>& order) {
            for (const auto& component : node.GetComponents()) {
                order.emplace(component.Get(), static_cast<uint32_t>(order.size()));
            }
            for (const auto& child : node.GetChildren()) {
                NumberComponents(*child, order);
            }
        }

    }  // namespace

    PhysicsWorld2D::PhysicsWorld2D(Scene& scene) : _scene(scene), _state(MakeUnique<PhysicsWorld2DState>()) {}

    PhysicsWorld2D::~PhysicsWorld2D() {
        Drop();
    }

    bool PhysicsWorld2D::IsBuilt() const {
        return B2_IS_NON_NULL(_state->world);
    }

    void PhysicsWorld2D::SetThreadCount(uint32_t threads) {
        _state->threads = threads;
    }

    const PhysicsWorld2DState& PhysicsWorld2D::GetState() const {
        return *_state;
    }

    void PhysicsWorld2D::AddWorld(PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>) {
        _state->worlds.push_back(&component);
    }

    void PhysicsWorld2D::RemoveWorld(PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>) {
        Vector<PhysicsWorld2DComponent*>& worlds = _state->worlds;
        const auto found = eastl::find(worlds.begin(), worlds.end(), &component);
        if (found == worlds.end()) {
            return;
        }
        const bool ran = found == worlds.begin();
        worlds.erase(found);
        if (ran) {
            Drop();
        }
    }

    void PhysicsWorld2D::ApplySettings(const PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>) {
        if (!IsBuilt() || _state->worlds.front() != &component) {
            return;
        }
        if (component.GetUnitsPerMeter() != _state->unitsPerMeter || component.GetSubSteps() != _state->subSteps) {
            Drop();
            return;
        }
        b2World_SetGravity(_state->world, ToGravity(component.GetGravity()));
    }

    void PhysicsWorld2D::Step(const PhysicsWorld2DComponent& component, float deltaTime, PassKey<PhysicsWorld2DComponent>) {
        if (_state->worlds.front() != &component) {
            return;
        }
        BE_PROFILE_SCOPE("PhysicsWorld2D::Step");
        _state->bodies.Compact();
        _state->colliders.Compact();
        if (!IsBuilt() && !Build(component)) {
            return;
        }
        ApplyChanges();
        {
            BE_PROFILE_SCOPE("b2World_Step");
            b2World_Step(_state->world, deltaTime, eastl::max(_state->subSteps, 1));
        }
        WriteBack();
    }

    void PhysicsWorld2D::AddBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        _state->bodies.Add(component);
    }

    void PhysicsWorld2D::RemoveBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        const b2BodyId body = _state->bodies.Get(component).body;
        if (b2Body_IsValid(body)) {
            b2DestroyBody(body);
        }
        _state->bodies.Remove(component);
    }

    void PhysicsWorld2D::ApplyEnabled(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        const b2BodyId body = _state->bodies.Get(component).body;
        if (!b2Body_IsValid(body)) {
            return;
        }
        if (!component.IsEnabled()) {
            b2Body_Disable(body);
            return;
        }
        // Box2D keeps no velocity for a disabled body: it starts with what the fields hold, which is also what was set while it was off
        const Vec3 linear = component.GetLinearVelocity();
        const Vec3 angular = component.GetAngularVelocity();
        b2Body_Enable(body);
        b2Body_SetLinearVelocity(body, {linear.x / _state->unitsPerMeter, linear.y / _state->unitsPerMeter});
        b2Body_SetAngularVelocity(body, angular.z);
    }

    void PhysicsWorld2D::ApplyLinearVelocity(const RigidBodyComponent& component, const Vec3& velocity, PassKey<RigidBodyComponent>) {
        const b2BodyId body = _state->bodies.Get(component).body;
        if (b2Body_IsValid(body)) {
            b2Body_SetLinearVelocity(body, {velocity.x / _state->unitsPerMeter, velocity.y / _state->unitsPerMeter});
        }
    }

    void PhysicsWorld2D::ApplyAngularVelocity(const RigidBodyComponent& component, const Vec3& velocity, PassKey<RigidBodyComponent>) {
        const b2BodyId body = _state->bodies.Get(component).body;
        if (b2Body_IsValid(body)) {
            b2Body_SetAngularVelocity(body, velocity.z);
        }
    }

    Optional<Vec3> PhysicsWorld2D::FindLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const {
        const b2BodyId body = _state->bodies.Get(component).body;
        if (!b2Body_IsValid(body) || !b2Body_IsEnabled(body)) {
            return {};
        }
        const b2Vec2 velocity = b2Body_GetLinearVelocity(body);
        return Vec3{velocity.x * _state->unitsPerMeter, velocity.y * _state->unitsPerMeter, 0.0f};
    }

    Optional<Vec3> PhysicsWorld2D::FindAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const {
        const b2BodyId body = _state->bodies.Get(component).body;
        if (!b2Body_IsValid(body) || !b2Body_IsEnabled(body)) {
            return {};
        }
        return Vec3{0.0f, 0.0f, b2Body_GetAngularVelocity(body)};
    }

    bool PhysicsWorld2D::IsAwake(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const {
        const b2BodyId body = _state->bodies.Get(component).body;
        return b2Body_IsValid(body) && b2Body_IsAwake(body);
    }

    void PhysicsWorld2D::AddCollider(ColliderComponent& component, PassKey<ColliderComponent>) {
        _state->colliders.Add(component);
    }

    void PhysicsWorld2D::RemoveCollider(ColliderComponent& component, PassKey<ColliderComponent>) {
        const b2ShapeId shape = _state->colliders.Get(component).shape;
        if (b2Shape_IsValid(shape)) {
            b2DestroyShape(shape, true);
        }
        _state->colliders.Remove(component);
    }

    bool PhysicsWorld2D::Build(const PhysicsWorld2DComponent& settings) {
        PhysicsWorld2DState& state = *_state;
        ThreadPool* const pool = CoreManager::GetTaskManager().GetThreadPool();
        b2WorldDef definition = b2DefaultWorldDef();
        definition.gravity = ToGravity(settings.GetGravity());
        state.bridge = MakeUnique<Box2dTaskBridge>(pool);
        state.bridge->ApplyTo(definition, WorldThreads(state.threads, pool));
        state.world = b2CreateWorld(&definition);
        if (!IsBuilt()) {
            state.bridge.reset();
            if (!state.buildFailureReported) {
                state.buildFailureReported = true;
                LOG_ERROR("Physics: no world for the scene '{}': Box2D holds as many as it can", _scene.GetName().CStr());
            }
            return false;
        }
        state.unitsPerMeter = settings.GetUnitsPerMeter();
        state.subSteps = settings.GetSubSteps();
        state.buildFailureReported = false;
        // The order of creation is part of the result: the same content builds the same world, however its components came to register
        SortRecordsByTree();
        return true;
    }

    void PhysicsWorld2D::Drop() {
        PhysicsWorld2DState& state = *_state;
        if (!IsBuilt()) {
            return;
        }
        b2DestroyWorld(state.world);
        state.world = b2_nullWorldId;
        state.bridge.reset();
        for (PhysicsBodyRecord& record : state.bodies.GetAll()) {
            record.body = b2_nullBodyId;
        }
        for (PhysicsColliderRecord& record : state.colliders.GetAll()) {
            record.shape = b2_nullShapeId;
        }
        state.layers.Clear();
    }

    void PhysicsWorld2D::SortRecordsByTree() {
        HashMap<const IComponent*, uint32_t> order;
        NumberComponents(_scene.GetRootNode(), order);
        _state->bodies.Sort(order);
        _state->colliders.Sort(order);
    }

    void PhysicsWorld2D::ApplyChanges() {
        for (PhysicsBodyRecord& record : _state->bodies.GetAll()) {
            if (!b2Body_IsValid(record.body)) {
                CreateBody(record);
            } else if (record.component->GetNode().FindTransform() == nullptr) {
                b2DestroyBody(record.body);
                record.body = b2_nullBodyId;
            }
        }
        for (PhysicsColliderRecord& record : _state->colliders.GetAll()) {
            const bool made = b2Shape_IsValid(record.shape);
            if (!record.component->IsEnabled()) {
                if (made) {
                    b2DestroyShape(record.shape, true);
                    record.shape = b2_nullShapeId;
                }
            } else if (!made) {
                CreateShape(record);
            }
        }
    }

    void PhysicsWorld2D::CreateBody(PhysicsBodyRecord& record) {
        const RigidBodyComponent& component = *record.component;
        const SceneNode& node = component.GetNode();
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return;
        }
        const Optional<PhysicsFrame> above = ComposeAbove(node);
        if (!above) {
            return;
        }
        const b2Transform pose = ComposePose(*above, node, *transform);
        const float unitsPerMeter = _state->unitsPerMeter;
        // Read while the record has no body: the fields
        const Vec3 linear = component.GetLinearVelocity();
        const Vec3 angular = component.GetAngularVelocity();

        b2BodyDef definition = b2DefaultBodyDef();
        definition.type = ToBox2d(component.GetBodyType());
        definition.position = b2ToPos({pose.p.x / unitsPerMeter, pose.p.y / unitsPerMeter});
        definition.rotation = pose.q;
        definition.linearVelocity = {linear.x / unitsPerMeter, linear.y / unitsPerMeter};
        definition.angularVelocity = angular.z;
        definition.linearDamping = component.GetLinearDamping();
        definition.angularDamping = component.GetAngularDamping();
        definition.gravityScale = component.GetGravityScale();
        definition.motionLocks.angularZ = component.IsRotationFixed();
        definition.isBullet = component.IsBullet();
        definition.enableSleep = component.IsSleepAllowed();
        definition.isEnabled = component.IsEnabled();
        definition.userData = record.component;
        record.body = b2CreateBody(_state->world, &definition);
        record.rotation = pose.q;
    }

    void PhysicsWorld2D::CreateShape(PhysicsColliderRecord& record) {
        const ColliderComponent& component = *record.component;
        const SceneNode& node = component.GetNode();
        const RigidBodyComponent* const body = FindBodyComponent(node);
        if (body == nullptr) {
            return;
        }
        const b2BodyId bodyId = _state->bodies.Get(*body).body;
        const TransformComponent* const transform = node.FindTransform();
        const Optional<PhysicsFrame> above = ComposeAbove(node);
        if (!b2Body_IsValid(bodyId) || transform == nullptr || !above) {
            return;
        }

        b2ShapeDef definition = b2DefaultShapeDef();
        definition.density = component.GetDensity();
        definition.material.friction = component.GetFriction();
        definition.material.restitution = component.GetRestitution();
        definition.isSensor = component.IsSensor();
        definition.filter.categoryBits = _state->layers.GetBit(component.GetCollisionLayer());
        definition.filter.maskBits = _state->layers.GetMask(component.GetCollisionMask());
        definition.userData = record.component;

        ColliderPlacement placement;
        placement.boxSize = PhysicsBoxSize(node);
        const Vec3 offset = component.GetOffset();
        const b2Vec2 fromPivot = b2Sub(b2MulSV(0.5f, placement.boxSize), PhysicsBoxPivot(node));
        placement.center = b2Add(fromPivot, {offset.x, offset.y});
        const Vec2 scale = transform->GetScale2D();
        placement.scale = b2MulSV(above->scale, {scale.x, scale.y});
        placement.unitsPerMeter = _state->unitsPerMeter;

        ColliderShapeBuilder builder(bodyId, definition, placement);
        component.BuildShape(builder);
        record.shape = builder.GetShape();
    }

    void PhysicsWorld2D::WriteBack() {
        const b2BodyEvents events = b2World_GetBodyEvents(_state->world);
        for (int32_t i = 0; i < events.moveCount; ++i) {
            const b2BodyMoveEvent& event = events.moveEvents[i];
            const RigidBodyComponent& component = *static_cast<const RigidBodyComponent*>(event.userData);
            const SceneNode& node = component.GetNode();
            TransformComponent* const transform = node.FindTransform();
            const Optional<PhysicsFrame> above = ComposeAbove(node);
            if (transform == nullptr || !above) {
                continue;
            }
            const b2Vec2 position = b2ToVec2(event.transform.p);
            WritePivot(*above, {position.x * _state->unitsPerMeter, position.y * _state->unitsPerMeter}, node, *transform);
            PhysicsBodyRecord& record = _state->bodies.Get(component);
            // A body that did not turn keeps the rotation of its transform as it is, a tilt off the Z axis included
            if (event.transform.q.c != record.rotation.c || event.transform.q.s != record.rotation.s) {
                WriteHeading(*above, event.transform.q, *transform);
                record.rotation = event.transform.q;
            }
        }
    }

}  // namespace BECore
