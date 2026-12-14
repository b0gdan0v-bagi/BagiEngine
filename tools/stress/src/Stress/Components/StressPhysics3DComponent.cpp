#include "StressPhysics3DComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <EASTL/algorithm.h>
#include <Events/SceneEvents.h>
#include <Generated/StressPhysics3DComponent.gen.hpp>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/ConvexHullColliderComponent.h>
#include <Physics/Components/MeshColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsWorld3D.h>
#include <Stress/StressContext.h>
#include <Stress/StressNames.h>

namespace BECore::Stress {

    namespace {

        constexpr Color kShelfColor{70, 82, 120, 255};
        constexpr Color kBoxColor{90, 104, 150, 255};
        constexpr Color kSphereColor{236, 164, 72, 255};
        constexpr Color kBlockColor{120, 190, 110, 255};
        constexpr Color kCapsuleColor{200, 110, 150, 255};

        struct NodeNames {
            static constexpr auto object = "Object"_intern;
            static constexpr auto floorMesh = "FloorMesh"_intern;
        };

        Color ColorOf(StressPhysicsShape shape) {
            switch (shape) {
                case StressPhysicsShape::Box:
                    return kBlockColor;
                case StressPhysicsShape::Capsule:
                    return kCapsuleColor;
                default:
                    return kSphereColor;
            }
        }

        IntrusivePtr<MeshRendererComponent> MakeBoxMesh(const Vec3& size, Color tint) {
            IntrusivePtr<MeshRendererComponent> mesh = New<MeshRendererComponent>();
            mesh->_shape = MeshShape::Box;
            mesh->_size = size;
            mesh->_material.tint = tint;
            return mesh;
        }

        /// A rounded box of @p size whose rounding is half its smallest side, which the renderer clamps to: the nearest picture of a ball and a capsule
        IntrusivePtr<MeshRendererComponent> MakeRoundedMesh(const Vec3& size, float radius, Color tint) {
            IntrusivePtr<MeshRendererComponent> mesh = MakeBoxMesh(size, tint);
            mesh->_shape = MeshShape::RoundedBox;
            mesh->_radius = radius;
            return mesh;
        }

    }  // namespace

    void StressPhysics3DComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &StressPhysics3DComponent::OnFixedUpdate>(this);
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressPhysics3DComponent::OnUpdate>(this);
    }

    void StressPhysics3DComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event) {
        StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr) {
            return;
        }
        RebuildIfStale(*context);
        MarkWhenReady(*context);
        const StressSettings& settings = context->GetSettings();
        // Not before: objects that come and go would keep the pile from settling
        if (settings.load.churn > 0 && context->IsReadyToMeasure()) {
            Churn(settings);
        }
        if (settings.load.physicsMode == StressPhysicsMode::Shaken) {
            Shake(event.deltaTime);
        }
    }

    void StressPhysics3DComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        // A frame without a fixed step shows a changed count too
        if (const StressContext* const context = FindStressContext(GetScene()); context != nullptr) {
            RebuildIfStale(*context);
        }
    }

    void StressPhysics3DComponent::RebuildIfStale(const StressContext& context) {
        const StressState& state = context.GetState();
        if (state.Version() != _builtVersion) {
            _builtVersion = state.Version();
            Rebuild(state.GetCount(), context.GetSettings());
        }
    }

    float StressPhysics3DComponent::FloorRise(const StressSettings& settings) const {
        return settings.load.physicsFloor == StressPhysicsFloor::Mesh ? kFloorRise3D : 0.0f;
    }

    void StressPhysics3DComponent::Rebuild(uint32_t count, const StressSettings& settings) {
        FindBox(settings);
        SyncBoxPictures();

        // From the tail, where a node is found at once
        while (!_objects.empty()) {
            GetNode().RemoveChild(_objects.back().node.Get());
            _objects.pop_back();
        }
        while (!_shelves.empty()) {
            GetNode().RemoveChild(_shelves.back().Get());
            _shelves.pop_back();
        }

        _field = BallField3D(count);
        if (const auto world = GetNode().GetComponent<PhysicsWorld3DComponent>()) {
            // A write makes the next step build the world anew, so only when the room changed
            const uint32_t room = count + kBodyMargin3D;
            if (world->GetMaxBodies() != room) {
                world->SetMaxBodies(room);
            }
        }
        if (PhysicsWorld3D* const physics = GetScene().FindSystem<PhysicsWorld3D>()) {
            physics->SetThreadCount(settings.load.physicsThreads);
            _builtAtStep = physics->GetStepCount();
        }
        if (_boxBody) {
            _boxTransform->SetPosition(_boxRest);
            _boxBody->SetLinearVelocity({});
        }

        if (settings.load.physicsMode == StressPhysicsMode::Settled) {
            MakeShelves(count, settings);
        }
        const Vec3 rise{0.0f, FloorRise(settings), 0.0f};
        _objects.resize(count);
        for (uint32_t i = 0; i < count; ++i) {
            MakeObject(_objects[i], ShapeOf(i, settings.load.physicsShape), _field.PlaceOf(i, settings.load.physicsMode) + rise, settings);
        }
    }

    void StressPhysics3DComponent::MakeShelves(uint32_t count, const StressSettings& settings) {
        const uint32_t shelves = _field.GetShelfCount(count);
        const float thickness = kShelfThickness3D * _field.GetRadius();
        const Vec3 size{2.0f * kBoxHalfExtent3D, thickness, 2.0f * kBoxHalfExtent3D};
        _shelves.reserve(shelves);
        for (uint32_t level = 1; level <= shelves; ++level) {
            const IntrusivePtr<SceneNode> shelf = GetNode().AddChild(StressPhysicsNodeNames::shelf);
            IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
            transform->SetPosition({0.0f, FloorRise(settings) + _field.GetShelfTop(level) - 0.5f * thickness, 0.0f});
            shelf->AddComponent(std::move(transform));
            // No body of its own: a shape of the static one of this node, which links no islands
            IntrusivePtr<BoxColliderComponent> collider = New<BoxColliderComponent>();
            collider->SetSize(size);
            shelf->AddComponent(std::move(collider));
            if (_meshes) {
                shelf->AddChild(StressPhysicsNodeNames::picture)->AddComponent(MakeBoxMesh(size, kShelfColor));
            }
            _shelves.push_back(shelf);
        }
    }

    void StressPhysics3DComponent::MarkWhenReady(StressContext& context) const {
        const PhysicsWorld3D* const physics = GetScene().FindSystem<PhysicsWorld3D>();
        if (context.IsReadyToMeasure() || physics == nullptr) {
            return;
        }
        const uint64_t stepped = physics->GetStepCount() - _builtAtStep;
        // Without a step since the objects were laid, the world does not hold them yet
        const bool ready = context.GetSettings().load.physicsMode == StressPhysicsMode::Shaken
                               ? stepped >= kShaken3DReadySteps
                               : stepped >= kSettled3DReadySteps || (stepped > 0 && PhysicsSimulation::GetInstance().MakeReport().awakeBodies == 0);
        if (ready) {
            context.SetReadyToMeasure(_builtVersion);
        }
    }

    void StressPhysics3DComponent::Churn(const StressSettings& settings) {
        const size_t replaced = eastl::min<size_t>(settings.load.churn, _objects.size());
        for (size_t i = 0; i < replaced; ++i) {
            Object& object = _objects[i];
            object.respawn = object.node->FindTransform()->GetPosition();
            GetNode().RemoveChild(object.node.Get());
            object.node.Reset();
        }
        // After every removal, so that the pools hand the same blocks out again
        for (size_t i = 0; i < replaced; ++i) {
            MakeObject(_objects[i], _objects[i].shape, _objects[i].respawn, settings);
        }
        eastl::rotate(_objects.begin(), _objects.begin() + static_cast<ptrdiff_t>(replaced), _objects.end());
    }

    void StressPhysics3DComponent::FindBox(const StressSettings& settings) {
        const SceneNode* const parent = GetNode().GetParent();
        if (!_boxBody && parent != nullptr) {
            for (const IntrusivePtr<SceneNode>& node : parent->GetChildren()) {
                if (node->GetName() == StressPhysicsNodeNames::box) {
                    _boxNode = node;
                    _boxTransform = node->GetComponent<TransformComponent>();
                    _boxBody = _boxTransform ? node->GetComponent<RigidBodyComponent>() : IntrusivePtr<RigidBodyComponent>();
                    if (_boxBody) {
                        _boxRest = _boxTransform->GetPosition();
                    }
                    break;
                }
            }
        }
        // The mesh floor is a shape of the box's own body, beside its box shape, which keeps what slips through a triangle from falling out of the scene
        if (_boxNode && settings.load.physicsFloor == StressPhysicsFloor::Mesh && !_floorMesh) {
            _floorMesh = _boxNode->AddChild(NodeNames::floorMesh);
            const IntrusivePtr<SceneNode>& floor = _floorMesh;
            floor->AddComponent(New<TransformComponent>());
            IntrusivePtr<MeshColliderComponent> collider = New<MeshColliderComponent>();
            collider->SetModel(_floorModel);
            floor->AddComponent(std::move(collider));
        }
    }

    void StressPhysics3DComponent::SyncBoxPictures() {
        if (!_boxNode || _meshes == _boxPictured) {
            return;
        }
        _boxPictured = _meshes;
        if (!_meshes) {
            for (const IntrusivePtr<SceneNode>& picture : _boxPictures) {
                picture->GetParent()->RemoveChild(picture.Get());
            }
            _boxPictures.clear();
            return;
        }
        for (const IntrusivePtr<SceneNode>& part : _boxNode->GetChildren()) {
            // The camera looks at the box from outside this wall: drawn, it would hide everything inside
            if (part->GetName() == StressPhysicsNodeNames::front) {
                continue;
            }
            if (const auto collider = part->GetComponent<BoxColliderComponent>()) {
                _boxPictures.push_back(part->AddChild(StressPhysicsNodeNames::picture));
                _boxPictures.back()->AddComponent(MakeBoxMesh(collider->GetSize(), kBoxColor));
            } else if (part == _floorMesh) {
                _boxPictures.push_back(part->AddChild(StressPhysicsNodeNames::picture));
                IntrusivePtr<ModelRendererComponent> model = New<ModelRendererComponent>();
                model->_model = _floorModel;
                _boxPictures.back()->AddComponent(std::move(model));
            }
        }
    }

    void StressPhysics3DComponent::MakeObject(Object& object, StressPhysicsShape shape, Vec3 centre, const StressSettings& settings) {
        const float radius = _field.GetRadius();
        object.shape = shape;
        object.node = GetNode().AddChild(NodeNames::object);
        IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
        transform->SetPosition(centre);
        if (shape == StressPhysicsShape::Hull) {
            // A shape bakes the scale into its sizes, and the picture below inherits it, so both are the gem at the size of the object
            const float scale = radius / kGemReach3D;
            transform->SetScale({scale, scale, scale});
        }
        object.node->AddComponent(std::move(transform));
        IntrusivePtr<RigidBodyComponent> body = New<RigidBodyComponent>();
        body->SetSleepAllowed(settings.load.physicsMode != StressPhysicsMode::Shaken);
        object.node->AddComponent(std::move(body));

        // On a child: a node keeps its three components without a heap block
        IntrusivePtr<SceneNode> picture;
        if (_meshes) {
            picture = object.node->AddChild(StressPhysicsNodeNames::picture);
        }
        switch (shape) {
            case StressPhysicsShape::Box: {
                const float side = 2.0f * kBoxHalfSide3D * radius;
                IntrusivePtr<BoxColliderComponent> box = New<BoxColliderComponent>();
                box->SetSize({side, side, side});
                object.node->AddComponent(std::move(box));
                if (picture) {
                    picture->AddComponent(MakeBoxMesh({side, side, side}, ColorOf(shape)));
                }
                break;
            }
            case StressPhysicsShape::Capsule: {
                const float capsuleRadius = kCapsuleRadius3D * radius;
                const float length = kCapsuleLength3D * radius;
                IntrusivePtr<CapsuleColliderComponent> capsule = New<CapsuleColliderComponent>();
                capsule->SetRadius(capsuleRadius);
                capsule->SetHeight(length);
                object.node->AddComponent(std::move(capsule));
                if (picture) {
                    picture->AddComponent(MakeRoundedMesh({2.0f * capsuleRadius, length, 2.0f * capsuleRadius}, capsuleRadius, ColorOf(shape)));
                }
                break;
            }
            case StressPhysicsShape::Hull: {
                IntrusivePtr<ConvexHullColliderComponent> hull = New<ConvexHullColliderComponent>();
                hull->SetModel(_hullModel);
                object.node->AddComponent(std::move(hull));
                if (picture) {
                    IntrusivePtr<ModelRendererComponent> model = New<ModelRendererComponent>();
                    model->_model = _hullModel;
                    picture->AddComponent(std::move(model));
                }
                break;
            }
            default: {
                IntrusivePtr<SphereColliderComponent> sphere = New<SphereColliderComponent>();
                sphere->SetRadius(radius);
                object.node->AddComponent(std::move(sphere));
                if (picture) {
                    picture->AddComponent(MakeRoundedMesh({2.0f * radius, 2.0f * radius, 2.0f * radius}, radius, ColorOf(shape)));
                }
                break;
            }
        }
    }

    void StressPhysics3DComponent::Shake(float deltaTime) {
        const PhysicsWorld3D* const physics = GetScene().FindSystem<PhysicsWorld3D>();
        if (!_boxBody || physics == nullptr || !(deltaTime > 0.0f)) {
            return;
        }
        // To the place and not by a speed of the path alone, so the rounding of the steps never adds up
        const Vec3 target = _boxRest + ShakeOffset3D(physics->GetStepCount() - _builtAtStep + 1, _field.GetRadius());
        _boxBody->SetLinearVelocity((target - _boxTransform->GetPosition()) * (1.0f / deltaTime));
    }

}  // namespace BECore::Stress
