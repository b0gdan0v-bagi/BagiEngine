#include "PhysicsWorld2D.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Scene/Scene.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsBodySync.h>
#include <Physics/Internal/PhysicsColliderSync.h>
#include <Physics/Internal/PhysicsContactSync.h>
#include <Physics/Internal/PhysicsDebugRender.h>
#include <Physics/Internal/PhysicsJointSync.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/PhysicsDebugDraw.h>
#include <Physics/PhysicsWorld3D.h>
#include <TaskSystem/TaskManager.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        /// The threads a new world asks for, as many as Box2D takes
        int32_t WorldThreads(uint32_t requested, const ThreadPool* pool) {
            return static_cast<int32_t>(eastl::min(RequestedPhysicsThreads(requested, pool), static_cast<uint32_t>(B2_MAX_WORKERS)));
        }

    }  // namespace

    PhysicsWorld2D::PhysicsWorld2D(Scene& scene) : _scene(scene), _state(MakeUnique<PhysicsWorld2DState>()) {}

    PhysicsWorld2D::~PhysicsWorld2D() {
        Drop();
    }

    void PhysicsWorld2D::OnOriginShift(const OriginShift& /*shift*/) {
        // A 3D scene has this system too, with no world in it
        if (IsBuilt()) {
            LOG_ERROR("A 2D physics world does not follow an origin shift: its bodies pull their nodes back to where they were");
        }
    }

    void PhysicsWorld2D::DrawOverlay(IRenderer& renderer) {
        const PhysicsDebugDrawOptions& options = PhysicsDebugDraw::GetInstance().GetOptions();
        // The 3D world draws its own scenes: the preview of this one would outline them flat
        if (options.enabled && FindWorldKind(&_scene) != PhysicsWorldKind::ThreeD) {
            DrawPhysicsDebug(*_state, options, renderer);
        }
    }

    bool PhysicsWorld2D::IsBuilt() const {
        return B2_IS_NON_NULL(_state->world);
    }

    bool PhysicsWorld2D::WillStep() const {
        return !_state->worlds.empty() && _state->worlds.front()->IsEnabled() && !_state->buildFailed;
    }

    void PhysicsWorld2D::SetThreadCount(uint32_t threads) {
        _state->threads = threads;
    }

    uint32_t PhysicsWorld2D::GetThreadCount() const {
        return IsBuilt() ? static_cast<uint32_t>(b2World_GetWorkerCount(_state->world)) : 0;
    }

    const PhysicsWorld2DState& PhysicsWorld2D::GetState() const {
        return *_state;
    }

    void PhysicsWorld2D::AddWorld(PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>) {
        if (!_state->worlds.empty()) {
            LOG_ERROR("Physics: the scene '{}' has a PhysicsWorld2DComponent already ('{}'), so that of the node '{}' does nothing while it is there", _scene.GetName().CStr(),
                      PhysicsNodePath(_state->worlds.front()->GetNode()), PhysicsNodePath(component.GetNode()));
        }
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
            // The next component has not tried yet
            _state->buildFailed = false;
        }
    }

    void PhysicsWorld2D::ApplySettings(const PhysicsWorld2DComponent& component, PassKey<PhysicsWorld2DComponent>) {
        if (!IsBuilt() || _state->worlds.front() != &component) {
            return;
        }
        ComponentProblems problems;
        const PhysicsWorldValues values = CheckWorldValues(component, problems);
        if (values.unitsPerMeter != _state->unitsPerMeter || values.subSteps != _state->subSteps) {
            Drop();  // the build says what it finds
            return;
        }
        LogPhysicsProblems(component, problems);
        const b2Vec2 gravity = b2World_GetGravity(_state->world);
        b2World_SetGravity(_state->world, values.gravity);
        b2World_SetHitEventThreshold(_state->world, values.hitSpeedThreshold);
        if (values.gravity.x != gravity.x || values.gravity.y != gravity.y) {
            // A sleeping body feels no gravity until something wakes it
            for (const PhysicsBodyRecord& record : _state->bodies.GetAll()) {
                if (b2Body_IsValid(record.body) && b2Body_GetType(record.body) == b2_dynamicBody) {
                    b2Body_SetAwake(record.body, true);
                }
            }
        }
    }

    bool PhysicsWorld2D::Step(const PhysicsWorld2DComponent& component, float deltaTime, PassKey<PhysicsWorld2DComponent>) {
        if (_state->worlds.front() != &component) {
            return false;
        }
        if (PhysicsWorld3D* const world3D = _scene.FindSystem<PhysicsWorld3D>()) {
            world3D->ReportCharactersIn2D({});
            world3D->ReportRopesIn2D({});
        }
        BE_PROFILE_SCOPE("PhysicsWorld2D::Step");
        _state->bodies.Compact();
        _state->colliders.Compact();
        _state->joints.Compact();
        if (!IsBuilt() && !Build(component)) {
            return false;
        }
        ReadStructure();
        SyncPhysicsBodies(*_state, deltaTime);
        SyncPhysicsColliders(*_state);
        SyncPhysicsJoints(*_state);
        PushPhysicsBodies(*_state, deltaTime);
        {
            BE_PROFILE_SCOPE("b2World_Step");
            b2World_Step(_state->world, deltaTime, _state->subSteps);
        }
        SettlePhysicsBodies(*_state);
        WritePhysicsBodies(*_state);
        ReadPhysicsContacts(*_state);
        ++_state->stepCount;
        // Last: a handler may remove anything, the component this step is of included
        SendPhysicsContacts(*_state);
        return true;
    }

    Span<const PhysicsContact> PhysicsWorld2D::GetContacts(PhysicsContactKind kind) const {
        const Vector<PhysicsContact>& contacts = _state->contacts[static_cast<size_t>(kind)];
        return {contacts.data(), contacts.size()};
    }

    uint64_t PhysicsWorld2D::GetStepCount() const {
        return _state->stepCount;
    }

    void PhysicsWorld2D::AddBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        _state->bodies.Add(component);
        _state->structureStale = true;
    }

    void PhysicsWorld2D::RemoveBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        DestroyPhysicsBody(*_state, _state->bodies.Get(component).body);
        _state->bodies.Remove(component);
        _state->structureStale = true;
    }

    void PhysicsWorld2D::ApplyEnabled(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        PhysicsBodyRecord& record = _state->bodies.Get(component);
        if (!b2Body_IsValid(record.body)) {
            return;
        }
        if (!component.IsEnabled()) {
            b2Body_Disable(record.body);
            return;
        }
        // Box2D keeps no velocity for a disabled body: it starts with what the fields hold, which is also what was set while it was off
        b2Body_Enable(record.body);
        ApplyPhysicsBodyVelocities(*_state, record);
    }

    void PhysicsWorld2D::ApplyField(const RigidBodyComponent& component, StringView field, PassKey<RigidBodyComponent>) {
        ApplyPhysicsBodyField(*_state, _state->bodies.Get(component), field);
    }

    void PhysicsWorld2D::ApplyLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        PhysicsBodyRecord& record = _state->bodies.Get(component);
        if (b2Body_IsValid(record.body)) {
            record.applied.linearVelocity = component.GetSettings().linearVelocity;
            ComponentProblems problems;
            b2Body_SetLinearVelocity(record.body, CheckLinearVelocity(record.applied.linearVelocity, _state->unitsPerMeter, problems));
            LogPhysicsProblems(component, problems);
        }
    }

    void PhysicsWorld2D::ApplyAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        PhysicsBodyRecord& record = _state->bodies.Get(component);
        if (b2Body_IsValid(record.body)) {
            record.applied.angularVelocity = component.GetSettings().angularVelocity;
            ComponentProblems problems;
            b2Body_SetAngularVelocity(record.body, CheckAngularVelocity(record.applied.angularVelocity, problems));
            LogPhysicsProblems(component, problems);
        }
    }

    void PhysicsWorld2D::ApplyHeldVelocities(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        PhysicsBodyRecord& record = _state->bodies.Get(component);
        if (b2Body_IsValid(record.body) && b2Body_IsEnabled(record.body)) {
            ApplyHeldPhysicsBodyVelocities(*_state, record);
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
        _state->structureStale = true;
    }

    void PhysicsWorld2D::RemoveCollider(ColliderComponent& component, PassKey<ColliderComponent>) {
        DestroyPhysicsShape(*_state, _state->colliders.Get(component));
        _state->colliders.Remove(component);
    }

    void PhysicsWorld2D::ApplyChange(const ColliderComponent& component, PassKey<ColliderComponent>) {
        PhysicsColliderRecord& record = _state->colliders.Get(component);
        record.stale = true;
        record.reported = false;
    }

    void PhysicsWorld2D::AddJoint(JointComponent& component, PassKey<JointComponent>) {
        _state->joints.Add(component);
        _state->structureStale = true;
    }

    void PhysicsWorld2D::RemoveJoint(JointComponent& component, PassKey<JointComponent>) {
        DestroyPhysicsJoint(_state->joints.Get(component));
        _state->joints.Remove(component);
    }

    void PhysicsWorld2D::ApplyChange(const JointComponent& component, StringView field, PassKey<JointComponent>) {
        PhysicsJointRecord& record = _state->joints.Get(component);
        record.stale = true;
        record.refused = PhysicsJointRefusal::None;
        if (field.empty() || field == "bodyA" || field == "bodyB") {
            _state->structureStale = true;
        }
    }

    bool PhysicsWorld2D::Build(const PhysicsWorld2DComponent& settings) {
        PhysicsWorld2DState& state = *_state;
        ThreadPool* const pool = CoreManager::GetTaskManager().GetThreadPool();
        ComponentProblems problems;
        const PhysicsWorldValues values = CheckWorldValues(settings, problems);
        b2WorldDef definition = b2DefaultWorldDef();
        definition.gravity = values.gravity;
        definition.hitEventThreshold = values.hitSpeedThreshold;
        state.bridge = MakeUnique<Box2dTaskBridge>(pool);
        state.bridge->ApplyTo(definition, WorldThreads(state.threads, pool));
        state.world = b2CreateWorld(&definition);
        if (!IsBuilt()) {
            state.bridge.reset();
            if (!state.buildFailed) {
                LOG_ERROR("Physics: no world for the scene '{}': Box2D holds as many as it can", _scene.GetName().CStr());
            }
            state.buildFailed = true;
            return false;
        }
        LogPhysicsProblems(settings, problems);
        state.unitsPerMeter = values.unitsPerMeter;
        state.subSteps = values.subSteps;
        state.buildFailed = false;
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
        // A record keeps nothing of a world that is gone
        for (PhysicsBodyRecord& record : state.bodies.GetAll()) {
            record = PhysicsBodyRecord{record.component};
        }
        for (PhysicsColliderRecord& record : state.colliders.GetAll()) {
            record = PhysicsColliderRecord{record.component};
        }
        for (PhysicsJointRecord& record : state.joints.GetAll()) {
            record = PhysicsJointRecord{record.component};
        }
        state.structureStale = true;
        state.layers.Clear();
        ClearPhysicsContacts(state);
    }

    void PhysicsWorld2D::SortRecordsByTree() {
        HashMap<const IComponent*, uint32_t> order;
        NumberPhysicsComponents(_scene.GetRootNode(), order);
        _state->bodies.Sort(order);
        _state->colliders.Sort(order);
        _state->joints.Sort(order);
    }

    void PhysicsWorld2D::ReadStructure() {
        PhysicsWorld2DState& state = *_state;
        if (!state.structureStale && state.seenMoveCount == _scene.GetMoveCount()) {
            return;
        }
        state.structureStale = false;
        state.seenMoveCount = _scene.GetMoveCount();
        for (PhysicsBodyRecord& record : state.bodies.GetAll()) {
            record.underMovingBody = FindMovingBodyNodeAbove(record.component->GetNode()) != nullptr;
        }
        for (PhysicsColliderRecord& record : state.colliders.GetAll()) {
            const SceneNode* const node = FindBodyNode(record.component->GetNode());
            record.owner = node != nullptr ? FindBodyComponent(*node) : nullptr;
        }
        for (PhysicsJointRecord& record : state.joints.GetAll()) {
            record.targets = FindPhysicsJointTargets(_scene.GetRootNode(), *record.component, state.pathSegment);
        }
    }

}  // namespace BECore
