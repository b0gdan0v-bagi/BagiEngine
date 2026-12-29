#include "ColliderEditSession.h"

namespace BECore {

    ColliderEditSession::ColliderEditSession() = default;

    // The component is held by a pointer whose class is complete here
    ColliderEditSession::~ColliderEditSession() = default;

    const ColliderComponent* ColliderEditSession::GetCollider() const {
        return _component.Get();
    }

    bool ColliderEditSession::Begin(Scene& scene, ColliderComponent& collider, ColliderHandleId handle, Vec2 point, float snapStep) {
        if (IsActive()) {
            return false;
        }
        const Optional<ColliderDimensions> stored = ReadColliderDimensions(collider);
        const Optional<ColliderOutline> outline = OutlineCollider(collider);
        if (!stored || !outline) {
            return false;
        }
        const auto grabbed = eastl::find_if(outline->handles.begin(), outline->handles.end(), [handle](const ColliderHandle& candidate) { return candidate.id == handle; });
        if (grabbed == outline->handles.end()) {
            return false;
        }
        _handle = handle;
        _snapStep = snapStep;
        Start(scene, collider, *stored, point, grabbed->position);
        return true;
    }

    void ColliderEditSession::Update(Scene& scene, Vec2 point, bool keepAspect) {
        if (!CanContinue(&scene)) {
            return;
        }
        // A press that has not moved is no edit: a size that fits the box of the node stays so
        const Optional<ColliderDimensions> dragged =
            point == _press ? Optional<ColliderDimensions>(_before) : DragColliderHandle(*_component, _before, _handle, point + _grip, {.snapStep = _snapStep, .keepAspect = keepAspect});
        Apply(dragged);
    }

    void ColliderEditSession::Write(const ColliderDimensions& dimensions) {
        WriteColliderDimensions(*_component, dimensions);
    }

    void ColliderEditSession::EmitEdit(ColliderEditPhase phase, const Scene* scene, SceneNode* node, ColliderComponent* component, const ColliderDimensions& before, const ColliderDimensions& after) {
        ColliderEditEvent::Emit(phase, scene, node, component, before, after);
    }

}  // namespace BECore
