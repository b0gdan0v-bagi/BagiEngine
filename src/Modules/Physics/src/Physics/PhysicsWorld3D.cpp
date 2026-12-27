#include "PhysicsWorld3D.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Scene/Origin/OriginShift.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/BoneAttachmentSystem.h>
#include <BECore/Time/Time.h>
#include <Generated/PhysicsWorld3D.gen.hpp>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/Character/PhysicsCharacters3D.h>
#include <Physics/Jolt/PhysicsBodySync3D.h>
#include <Physics/Jolt/PhysicsColliderShapes3D.h>
#include <Physics/Jolt/PhysicsColliderSync3D.h>
#include <Physics/Jolt/PhysicsContacts3D.h>
#include <Physics/Jolt/PhysicsDebugRender3D.h>
#include <Physics/Jolt/PhysicsJointSync3D.h>
#include <Physics/Jolt/PhysicsOriginShift3D.h>
#include <Physics/Jolt/PhysicsSensors3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/Jolt/Rope/PhysicsRopes3D.h>
#include <Physics/PhysicsDebugDraw.h>
#include <Physics/PhysicsWorld2D.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    PhysicsWorld3D::PhysicsWorld3D(Scene& scene) : _scene(scene), _state(MakeUnique<PhysicsWorld3DState>()) {
        Subscribe<ModelEvents::ModelReloadedEvent, &PhysicsWorld3D::OnModelReloaded>(this);
        Subscribe<SceneEvents::SceneUpdateEvent, &PhysicsWorld3D::OnSceneUpdate>(this);
    }

    PhysicsWorld3D::~PhysicsWorld3D() {
        Drop();
    }

    void PhysicsWorld3D::DrawOverlay(IRenderer& renderer) {
        const PhysicsDebugDrawOptions& options = PhysicsDebugDraw::GetInstance().GetOptions();
        if (options.enabled) {
            FlushPhysicsPairs3D(*_state);
            DrawPhysicsDebug3D(*_state, _scene, options, renderer);
        }
    }

    void PhysicsWorld3D::BeforeOriginShift(const OriginShift& /*shift*/) {
        if (IsBuilt()) {
            NotePhysicsOriginShift3D(*_state);
        }
    }

    void PhysicsWorld3D::OnOriginShift(const OriginShift& shift) {
        if (IsBuilt()) {
            ShiftPhysicsOrigin3D(*_state, shift.offset);
        }
    }

    bool PhysicsWorld3D::IsBuilt() const {
        return _state->world.IsBuilt();
    }

    bool PhysicsWorld3D::WillStep() const {
        return !_state->worlds.empty() && _state->worlds.front()->IsEnabled();
    }

    Span<const PhysicsContact> PhysicsWorld3D::GetContacts(PhysicsContactKind kind) const {
        const Vector<PhysicsContact>& contacts = _state->contacts[static_cast<size_t>(kind)];
        return {contacts.data(), contacts.size()};
    }

    size_t PhysicsWorld3D::CountTouchingPairs() {
        FlushPhysicsPairs3D(*_state);
        return _state->touching.size();
    }

    uint64_t PhysicsWorld3D::GetStepCount() const {
        return _state->stepCount;
    }

    void PhysicsWorld3D::SetThreadCount(uint32_t threads) {
        _state->threads = threads;
    }

    uint32_t PhysicsWorld3D::GetThreadCount() const {
        return _state->world.GetThreadCount();
    }

    uint32_t PhysicsWorld3D::GetModelCookCount() const {
        return _state->modelShapes.GetCookCount();
    }

    const PhysicsWorld3DState& PhysicsWorld3D::GetState() const {
        return *_state;
    }

    void PhysicsWorld3D::AddWorld(PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>) {
        if (!_state->worlds.empty()) {
            LOG_ERROR("Physics: the scene '{}' has a PhysicsWorld3DComponent already ('{}'), so that of the node '{}' does nothing while it is there", _scene.GetName().CStr(),
                      PhysicsNodePath(_state->worlds.front()->GetNode()), PhysicsNodePath(component.GetNode()));
        }
        _state->worlds.push_back(&component);
        static_cast<void>(IsRunIn2D());
    }

    void PhysicsWorld3D::RemoveWorld(PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>) {
        Vector<PhysicsWorld3DComponent*>& worlds = _state->worlds;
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

    void PhysicsWorld3D::ApplySettings(const PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>) {
        PhysicsWorld3DState& state = *_state;
        if (!IsBuilt() || state.worlds.front() != &component) {
            return;
        }
        ComponentProblems problems;
        const PhysicsWorld3DValues values = CheckWorld3DValues(component, problems);
        if (values.unitsPerMeter != state.built.unitsPerMeter || values.collisionSteps != state.built.collisionSteps || values.maxBodies != state.built.maxBodies) {
            Drop();  // the build says what it finds
            return;
        }
        LogPhysicsProblems(component, problems);
        const bool gravityChanged = !(values.gravity == state.built.gravity);
        state.built.gravity = values.gravity;
        state.built.hitSpeedThreshold = values.hitSpeedThreshold;
        state.world.SetGravity(ToJolt(values.gravity));
        if (gravityChanged) {
            // A sleeping body feels no gravity until something wakes it
            JPH::BodyInterface& bodies = state.world.GetSystem().GetBodyInterfaceNoLock();
            for (const PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
                if (!record.body.IsInvalid() && bodies.IsAdded(record.body) && bodies.GetMotionType(record.body) == JPH::EMotionType::Dynamic) {
                    bodies.ActivateBody(record.body);
                }
            }
        }
    }

    bool PhysicsWorld3D::Step(const PhysicsWorld3DComponent& component, float deltaTime, PassKey<PhysicsWorld3DComponent>) {
        PhysicsWorld3DState& state = *_state;
        if (state.worlds.front() != &component) {
            return false;
        }
        if (IsRunIn2D()) {
            Drop();
            return false;
        }
        BE_PROFILE_SCOPE("PhysicsWorld3D::Step");
        state.bodies.Compact();
        state.colliders.Compact();
        state.joints.Compact();
        state.characters.Compact();
        state.ropes.Compact();
        if (!IsBuilt()) {
            Build(component);
        }
        ReadStructure();
        SyncPhysicsBodies3D(state, deltaTime);
        SyncPhysicsCharacters3D(state);
        SyncPhysicsColliders3D(state);
        SyncPhysicsBodyShapes3D(state);
        SyncPhysicsJoints3D(state);
        PushPhysicsBodies3D(state, deltaTime);
        if (state.broadPhaseStale) {
            // Jolt's advice for bodies that come or move in bulk
            state.broadPhaseStale = false;
            state.world.GetSystem().OptimizeBroadPhase();
        }
        StepPhysicsCharacters3D(state, deltaTime);
        // The bodies hold the shapes of the colliders that are there now, so nothing points to these any more
        state.retiredTags.clear();
        state.listener.SetHitSpeed(state.built.hitSpeedThreshold);
        const PhysicsDebugDrawOptions& debug = PhysicsDebugDraw::GetInstance().GetOptions();
        state.listener.SetKeepPlaces(debug.enabled && debug.contacts);
        // The listener reads the pairs on the workers: one of a shape that is gone or remade would pass for one that persists
        FlushPhysicsPairs3D(state);
        const Time::Clock::time_point updateStart = Time::Clock::now();
        const JPH::EPhysicsUpdateError error = state.world.Step(deltaTime);
        state.stepMs = std::chrono::duration<float, std::milli>(Time::Clock::now() - updateStart).count();
        if (error != JPH::EPhysicsUpdateError::None && !state.updateErrorReported) {
            state.updateErrorReported = true;
            LOG_ERROR("Physics: the Jolt world of the scene '{}' ran out of room in a step (error {}): it drops contacts, raise 'maxBodies'", _scene.GetName().CStr(), static_cast<uint32_t>(error));
        }
        SettlePhysicsBodies3D(state);
        WritePhysicsBodies3D(state);
        // After the write-back: a pin on a body holds where the body is now
        StepPhysicsRopes3D(state, _scene, deltaTime);
        ReadPhysicsContacts3D(state);
        UpdatePhysicsSensors3D(state);
        ++state.stepCount;
        const uint64_t step = state.stepCount;
        // A step made by a handler sends its own contacts, and a world that was dropped has none to send
        SendPhysicsContacts(state.contacts, [this, step]() { return IsBuilt() && _state->stepCount == step; });
        return true;
    }

    void PhysicsWorld3D::Build(const PhysicsWorld3DComponent& settings) {
        PhysicsWorld3DState& state = *_state;
        ComponentProblems problems;
        state.built = CheckWorld3DValues(settings, problems);
        ThreadPool* const pool = CoreManager::GetTaskManager().GetThreadPool();
        JoltWorldSettings world;
        world.maxBodies = state.built.maxBodies;
        world.collisionSteps = state.built.collisionSteps;
        world.threads = RequestedPhysicsThreads(state.threads, pool);
        world.pool = pool;
        world.gravity = ToJolt(state.built.gravity);
        state.world.Build(world);
        state.listener.SetTouching(state.touching);
        state.world.GetSystem().SetContactListener(&state.listener);
        state.updateErrorReported = false;
        state.broadPhaseStale = true;
        LogPhysicsProblems(settings, problems);
        ReleasePhysicsPreview3D(state);
        // The order of creation is part of the result: the same content builds the same world, however its components came to register
        SortRecordsByTree();
    }

    void PhysicsWorld3D::Drop() {
        PhysicsWorld3DState& state = *_state;
        if (!IsBuilt()) {
            return;
        }
        // A character holds its system, so it goes first
        for (PhysicsCharacterRecord3D& record : state.characters.GetAll()) {
            record = PhysicsCharacterRecord3D{record.component};
        }
        state.nextCharacterId = 1;
        state.world.Reset();
        // A record keeps nothing of a world that is gone
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            record = PhysicsBodyRecord3D{record.component};
        }
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            record = PhysicsColliderRecord3D{record.component};
        }
        for (PhysicsJointRecord3D& record : state.joints.GetAll()) {
            record = PhysicsJointRecord3D{record.component};
        }
        for (PhysicsRopeRecord3D& record : state.ropes.GetAll()) {
            record = PhysicsRopeRecord3D{record.component};
        }
        state.retiredTags.clear();
        state.emptyShape = nullptr;
        state.jointFilter.Clear();
        state.layers.Clear();
        state.stepMs = 0.0f;
        state.listener.SetLayersUsed(false);
        ClearPhysicsContacts3D(state);
        ClearPhysicsSensors3D(state);
        state.structureStale = true;
    }

    void PhysicsWorld3D::OnModelReloaded(const ModelEvents::ModelReloadedEvent& event) {
        for (PhysicsColliderRecord3D& record : _state->colliders.GetAll()) {
            if (record.modelPath == event.path) {
                record.stale = true;
            }
            // Dropped whole: a stale preview takes its model again only when it had one, and one that failed to load is to be tried too
            if (record.preview.modelPath == event.path) {
                record.preview = {};
            }
        }
    }

    void PhysicsWorld3D::AddBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        _state->bodies.Add(component);
        _state->structureStale = true;
    }

    void PhysicsWorld3D::RemoveBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        DestroyPhysicsBody3D(*_state, _state->bodies.Get(component));
        _state->bodies.Remove(component);
        _state->structureStale = true;
    }

    void PhysicsWorld3D::ApplyEnabled(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        if (IsBuilt()) {
            SwitchPhysicsBody3D(*_state, _state->bodies.Get(component), component.IsEnabled());
        }
    }

    void PhysicsWorld3D::ApplyLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        PhysicsBodyRecord3D& record = _state->bodies.Get(component);
        if (IsBuilt()) {
            ApplyPhysicsBodyField3D(*_state, record, "linearVelocity");
        }
    }

    void PhysicsWorld3D::ApplyAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        PhysicsBodyRecord3D& record = _state->bodies.Get(component);
        if (IsBuilt()) {
            ApplyPhysicsBodyField3D(*_state, record, "angularVelocity");
        }
    }

    void PhysicsWorld3D::ApplyHeldVelocities(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        if (IsBuilt()) {
            ApplyHeldPhysicsBodyVelocities3D(*_state, _state->bodies.Get(component));
        }
    }

    void PhysicsWorld3D::ApplyField(const RigidBodyComponent& component, StringView field, PassKey<RigidBodyComponent>) {
        PhysicsBodyRecord3D& record = _state->bodies.Get(component);
        // The type of a body says what may stand below it, and a body that is refused for its type may now be made
        if (field.empty() ? component.GetBodyType() != record.type : field == "bodyType") {
            _state->structureStale = true;
        }
        if (IsBuilt()) {
            ApplyPhysicsBodyField3D(*_state, record, field);
        }
    }

    Optional<Vec3> PhysicsWorld3D::FindLinearVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const {
        const PhysicsWorld3DState& state = *_state;
        const JPH::BodyID body = state.bodies.Get(component).body;
        const JPH::BodyInterface& bodies = state.world.GetSystem().GetBodyInterfaceNoLock();
        if (body.IsInvalid() || !bodies.IsAdded(body)) {
            return {};
        }
        return ToVec3(bodies.GetLinearVelocity(body)) * state.built.unitsPerMeter;
    }

    Optional<Vec3> PhysicsWorld3D::FindAngularVelocity(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const {
        const PhysicsWorld3DState& state = *_state;
        const JPH::BodyID body = state.bodies.Get(component).body;
        const JPH::BodyInterface& bodies = state.world.GetSystem().GetBodyInterfaceNoLock();
        if (body.IsInvalid() || !bodies.IsAdded(body)) {
            return {};
        }
        return ToVec3(bodies.GetAngularVelocity(body));
    }

    bool PhysicsWorld3D::IsAwake(const RigidBodyComponent& component, PassKey<RigidBodyComponent>) const {
        const JPH::BodyID body = _state->bodies.Get(component).body;
        return !body.IsInvalid() && _state->world.GetSystem().GetBodyInterfaceNoLock().IsActive(body);
    }

    void PhysicsWorld3D::AddCollider(ColliderComponent& component, PassKey<ColliderComponent>) {
        _state->colliders.Add(component);
        _state->structureStale = true;
    }

    void PhysicsWorld3D::RemoveCollider(ColliderComponent& component, PassKey<ColliderComponent>) {
        PhysicsColliderRecord3D& record = _state->colliders.Get(component);
        EndPhysicsSensorVisitors3D(*_state, record);
        if (record.tag != nullptr) {
            // A body may hold the shape, and Jolt reads the tag through it, until the next step has taken the shape from the body. A query until then
            // finds a tag that names nobody
            record.tag->collider = nullptr;
            _state->retiredTags.push_back(eastl::move(record.tag));
        }
        for (PhysicsCharacterRecord3D& character : _state->characters.GetAll()) {
            if (character.collider == &component) {
                DropPhysicsCharacter3D(*_state, character);
                character.collider = nullptr;
            }
        }
        _state->colliders.Remove(component);
    }

    void PhysicsWorld3D::ApplyChange(const ColliderComponent& component, PassKey<ColliderComponent>) {
        PhysicsColliderRecord3D& record = _state->colliders.Get(component);
        record.stale = true;
        record.reported = false;
        record.preview.stale = true;
    }

    void PhysicsWorld3D::AddCharacter(CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) {
        _state->characters.Add(component);
        _state->structureStale = true;
    }

    void PhysicsWorld3D::RemoveCharacter(CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) {
        DropPhysicsCharacter3D(*_state, _state->characters.Get(component));
        _state->characters.Remove(component);
        // Its colliders may now belong to a body above
        _state->structureStale = true;
    }

    void PhysicsWorld3D::ApplyEnabled(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) {
        if (!component.IsEnabled()) {
            DropPhysicsCharacter3D(*_state, _state->characters.Get(component));
        }
    }

    void PhysicsWorld3D::ApplyChange(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) {
        _state->characters.Get(component).stale = true;
    }

    void PhysicsWorld3D::Jump(const CharacterControllerComponent& component, float speed, PassKey<CharacterControllerComponent>) {
        PhysicsCharacterRecord3D& record = _state->characters.Get(component);
        if (record.character != nullptr && speed > 0.0f) {
            record.jumpSpeed = speed;
        }
    }

    std::expected<CharacterWalkProgress, CharacterWalkRefusal> PhysicsWorld3D::StartWalk(const CharacterControllerComponent& component, const Vec3& point, const CharacterWalkOptions& options,
                                                                                         PassKey<CharacterControllerComponent>) {
        PhysicsCharacterRecord3D& record = _state->characters.Get(component);
        if (const auto started = StartPhysicsWalk3D(*_state, record, point, options); !started) {
            return std::unexpected(started.error());
        }
        return MakePhysicsWalkProgress3D(*_state, record.walk);
    }

    void PhysicsWorld3D::StopWalk(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) {
        StopPhysicsWalk3D(_state->characters.Get(component).walk);
    }

    Optional<CharacterWalkProgress> PhysicsWorld3D::FindWalk(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const {
        const PhysicsCharacterRecord3D& record = _state->characters.Get(component);
        if (record.character == nullptr) {
            return {};
        }
        return MakePhysicsWalkProgress3D(*_state, record.walk);
    }

    void PhysicsWorld3D::ApplyHeldMotion(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) {
        PhysicsCharacterRecord3D& record = _state->characters.Get(component);
        if (record.character != nullptr) {
            GiveHeldCharacterMotion3D(*_state, record);
        }
    }

    Optional<CharacterMotion> PhysicsWorld3D::FindMotion(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const {
        const PhysicsCharacterRecord3D& record = _state->characters.Get(component);
        if (record.character == nullptr) {
            return {};
        }
        return CharacterMotion{ToVec3(record.character->GetLinearVelocity()) * _state->built.unitsPerMeter, record.jumpSpeed};
    }

    Vec3 PhysicsWorld3D::FindVelocity(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const {
        return _state->characters.Get(component).velocity;
    }

    CharacterGroundState PhysicsWorld3D::FindGroundState(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const {
        const PhysicsCharacterRecord3D& record = _state->characters.Get(component);
        if (record.character != nullptr) {
            switch (record.character->GetGroundState()) {
                case JPH::CharacterBase::EGroundState::OnGround:
                    return CharacterGroundState::OnGround;
                case JPH::CharacterBase::EGroundState::OnSteepGround:
                    return CharacterGroundState::OnSteepGround;
                case JPH::CharacterBase::EGroundState::NotSupported:
                    return CharacterGroundState::NotSupported;
                case JPH::CharacterBase::EGroundState::InAir:
                    break;
            }
        }
        return CharacterGroundState::InAir;
    }

    Vec3 PhysicsWorld3D::FindGroundNormal(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const {
        const PhysicsCharacterRecord3D& record = _state->characters.Get(component);
        if (record.character == nullptr || record.character->GetGroundState() == JPH::CharacterBase::EGroundState::InAir) {
            return {};
        }
        return ToVec3(record.character->GetGroundNormal());
    }

    SceneNode* PhysicsWorld3D::FindGroundNode(const CharacterControllerComponent& component, PassKey<CharacterControllerComponent>) const {
        return _state->characters.Get(component).ground.Get();
    }

    void PhysicsWorld3D::ReportCharactersIn2D(PassKey<PhysicsWorld2D>) {
        for (PhysicsCharacterRecord3D& record : _state->characters.GetAll()) {
            if (record.component == nullptr || !record.component->IsEnabled() || record.refused == PhysicsCharacterRefusal::TwoDimensional) {
                continue;
            }
            record.refused = PhysicsCharacterRefusal::TwoDimensional;
            const SceneNode& node = record.component->GetNode();
            LOG_ERROR("Physics: no character for the node '{}': {}", PhysicsNodePath(node), DescribeCharacterRefusal3D(record.refused, node));
        }
    }

    void PhysicsWorld3D::OnSceneUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (!_scene.IsActive() || !IsBuilt()) {
            return;
        }
        // A pin may hold by a node that follows a joint, and a node may follow a joint a rope drives. The attachments' own handler runs before
        // this one or after it, so they follow here on both sides of the write
        BoneAttachmentSystem* const attachments = _state->ropes.GetAll().empty() ? nullptr : _scene.FindSystem<BoneAttachmentSystem>();
        if (attachments != nullptr) {
            attachments->Follow();
        }
        WritePhysicsRopeSkins3D(*_state, _scene);
        if (attachments != nullptr) {
            attachments->Follow();
        }
    }

    void PhysicsWorld3D::AddRope(RopeComponent& component, PassKey<RopeComponent>) {
        _state->ropes.Add(component);
    }

    void PhysicsWorld3D::RemoveRope(RopeComponent& component, PassKey<RopeComponent>) {
        _state->ropes.Remove(component);
    }

    void PhysicsWorld3D::ApplyEnabled(const RopeComponent& component, PassKey<RopeComponent>) {
        if (!component.IsEnabled()) {
            UnlayPhysicsRope3D(_state->ropes.Get(component));
        }
    }

    void PhysicsWorld3D::ApplyChange(const RopeComponent& component, PassKey<RopeComponent>) {
        _state->ropes.Get(component).stale = true;
    }

    void PhysicsWorld3D::SwitchPin(const RopeComponent& component, RopeEnd end, float blendSeconds, PassKey<RopeComponent>) {
        _state->ropes.Get(component).ends[static_cast<size_t>(end)].asked = blendSeconds;
    }

    Span<const Vec3> PhysicsWorld3D::FindParticles(const RopeComponent& component, PassKey<RopeComponent>) const {
        const Vector<Vec3>& particles = _state->ropes.Get(component).particles;
        return {particles.data(), particles.size()};
    }

    void PhysicsWorld3D::ReportRopesIn2D(PassKey<PhysicsWorld2D>) {
        for (PhysicsRopeRecord3D& record : _state->ropes.GetAll()) {
            if (record.component == nullptr || !record.component->IsEnabled() || record.refused == PhysicsRopeRefusal::TwoDimensional) {
                continue;
            }
            record.refused = PhysicsRopeRefusal::TwoDimensional;
            LOG_ERROR("Physics: the rope of the node '{}': {}", PhysicsNodePath(record.component->GetNode()), DescribeRopeRefusal3D(record.refused));
        }
    }

    void PhysicsWorld3D::AddJoint(JointComponent& component, PassKey<JointComponent>) {
        _state->joints.Add(component);
        _state->structureStale = true;
    }

    void PhysicsWorld3D::RemoveJoint(JointComponent& component, PassKey<JointComponent>) {
        DropPhysicsJoint3D(*_state, _state->joints.Get(component));
        _state->joints.Remove(component);
        // A body with no collider was there for the joint
        _state->structureStale = true;
    }

    void PhysicsWorld3D::ApplyChange(const JointComponent& component, StringView field, PassKey<JointComponent>) {
        PhysicsJointRecord3D& record = _state->joints.Get(component);
        record.stale = true;
        record.refused = PhysicsJointRefusal::None;
        if (field.empty() || field == "bodyA" || field == "bodyB") {
            _state->structureStale = true;
        }
    }

    void PhysicsWorld3D::SortRecordsByTree() {
        HashMap<const IComponent*, uint32_t> order;
        NumberPhysicsComponents(_scene.GetRootNode(), order);
        _state->bodies.Sort(order);
        _state->colliders.Sort(order);
        _state->joints.Sort(order);
        _state->characters.Sort(order);
        _state->ropes.Sort(order);
    }

    void PhysicsWorld3D::ReadStructure() {
        PhysicsWorld3DState& state = *_state;
        if (!state.structureStale && state.seenMoveCount == _scene.GetMoveCount()) {
            return;
        }
        state.structureStale = false;
        state.seenMoveCount = _scene.GetMoveCount();
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            record.type = record.component->GetBodyType();
            record.underMovingBody = FindMovingBodyNodeAbove(record.component->GetNode()) != nullptr;
            record.jointed = false;
        }
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            const SceneNode* const characterNode = FindCharacterNode(record.component->GetNode());
            record.character = characterNode != nullptr ? FindCharacterComponent(*characterNode) : nullptr;
            const SceneNode* const node = characterNode == nullptr ? FindBodyNode(record.component->GetNode()) : nullptr;
            record.owner = node != nullptr ? FindBodyComponent(*node) : nullptr;
        }
        for (PhysicsJointRecord3D& record : state.joints.GetAll()) {
            record.targets = FindPhysicsJointTargets(_scene.GetRootNode(), *record.component, state.pathSegment);
            for (const RigidBodyComponent* const body : {record.targets.bodyA, record.targets.bodyB}) {
                if (body != nullptr) {
                    state.bodies.Get(*body).jointed = true;
                }
            }
        }
    }

    bool PhysicsWorld3D::IsRunIn2D() {
        PhysicsWorld3DState& state = *_state;
        const PhysicsWorld2D* const world2D = _scene.FindSystem<PhysicsWorld2D>();
        if (world2D == nullptr || world2D->GetState().worlds.empty()) {
            state.conflictReported = false;
            return false;
        }
        if (!state.conflictReported && !state.worlds.empty()) {
            state.conflictReported = true;
            LOG_ERROR("Physics: the scene '{}' has a PhysicsWorld2DComponent ('{}'), so it is simulated in 2D and the PhysicsWorld3DComponent of '{}' does nothing", _scene.GetName().CStr(),
                      PhysicsNodePath(world2D->GetState().worlds.front()->GetNode()), PhysicsNodePath(state.worlds.front()->GetNode()));
        }
        return true;
    }

}  // namespace BECore
