#include "PhysicsWorld3D.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Scene/Scene.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsWorld2D.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        JPH::Vec3 ToJolt(const Vec3& value) {
            return JPH::Vec3(value.x, value.y, value.z);
        }

    }  // namespace

    PhysicsWorld3D::PhysicsWorld3D(Scene& scene) : _scene(scene), _state(MakeUnique<PhysicsWorld3DState>()) {}

    PhysicsWorld3D::~PhysicsWorld3D() {
        Drop();
    }

    bool PhysicsWorld3D::IsBuilt() const {
        return _state->world.IsBuilt();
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
        state.built.gravity = values.gravity;
        state.world.SetGravity(ToJolt(values.gravity));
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
        if (!IsBuilt()) {
            Build(component);
        }
        ReadStructure();
        const JPH::EPhysicsUpdateError error = state.world.Step(deltaTime);
        if (error != JPH::EPhysicsUpdateError::None && !state.updateErrorReported) {
            state.updateErrorReported = true;
            LOG_ERROR("Physics: the Jolt world of the scene '{}' ran out of room in a step (error {}): it drops contacts, raise 'maxBodies'", _scene.GetName().CStr(), static_cast<uint32_t>(error));
        }
        ++state.stepCount;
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
        state.updateErrorReported = false;
        LogPhysicsProblems(settings, problems);
        // The order of creation is part of the result: the same content builds the same world, however its components came to register
        SortRecordsByTree();
    }

    void PhysicsWorld3D::Drop() {
        PhysicsWorld3DState& state = *_state;
        if (!IsBuilt()) {
            return;
        }
        state.world.Reset();
        // A record keeps nothing of a world that is gone
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            record = PhysicsBodyRecord3D{record.component};
        }
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            record = PhysicsColliderRecord3D{record.component};
        }
        state.structureStale = true;
    }

    void PhysicsWorld3D::AddBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        _state->bodies.Add(component);
        _state->structureStale = true;
    }

    void PhysicsWorld3D::RemoveBody(RigidBodyComponent& component, PassKey<RigidBodyComponent>) {
        _state->bodies.Remove(component);
        _state->structureStale = true;
    }

    void PhysicsWorld3D::ApplyField(const RigidBodyComponent& component, StringView field, PassKey<RigidBodyComponent>) {
        PhysicsBodyRecord3D& record = _state->bodies.Get(component);
        // The type of a body says what may stand below it, and a body that is refused for its type may now be made
        if (field.empty() ? component.GetBodyType() != record.type : field == "bodyType") {
            _state->structureStale = true;
        }
    }

    Optional<Vec3> PhysicsWorld3D::FindLinearVelocity(const RigidBodyComponent&, PassKey<RigidBodyComponent>) const {
        return {};
    }

    Optional<Vec3> PhysicsWorld3D::FindAngularVelocity(const RigidBodyComponent&, PassKey<RigidBodyComponent>) const {
        return {};
    }

    bool PhysicsWorld3D::IsAwake(const RigidBodyComponent&, PassKey<RigidBodyComponent>) const {
        return false;
    }

    void PhysicsWorld3D::AddCollider(ColliderComponent& component, PassKey<ColliderComponent>) {
        _state->colliders.Add(component);
        _state->structureStale = true;
    }

    void PhysicsWorld3D::RemoveCollider(ColliderComponent& component, PassKey<ColliderComponent>) {
        _state->colliders.Remove(component);
    }

    void PhysicsWorld3D::ApplyChange(const ColliderComponent& component, PassKey<ColliderComponent>) {
        _state->colliders.Get(component).stale = true;
    }

    void PhysicsWorld3D::SortRecordsByTree() {
        HashMap<const IComponent*, uint32_t> order;
        NumberPhysicsComponents(_scene.GetRootNode(), order);
        _state->bodies.Sort(order);
        _state->colliders.Sort(order);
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
        }
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            const SceneNode* const node = FindBodyNode(record.component->GetNode());
            record.owner = node != nullptr ? FindBodyComponent(*node) : nullptr;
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
