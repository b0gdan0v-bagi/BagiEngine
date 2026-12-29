#include "RopeEditSession.h"

namespace BECore {

    RopeEditSession::RopeEditSession() = default;

    // The component is held by a pointer whose class is complete here
    RopeEditSession::~RopeEditSession() = default;

    const RopeComponent* RopeEditSession::GetRope() const {
        return _component.Get();
    }

    bool RopeEditSession::Begin(Scene& scene, RopeComponent& rope, RopeEnd end, Vec2 point) {
        if (IsActive()) {
            return false;
        }
        const auto handles = FindRopeHandles(rope, _pathBuffer);
        const auto grabbed = eastl::find_if(handles.begin(), handles.end(), [end](const RopeHandle& handle) { return handle.end == end; });
        if (grabbed == handles.end()) {
            return false;
        }
        _end = end;
        Start(scene, rope, (end == RopeEnd::Start ? rope.GetStart() : rope.GetEnd()).offset, point, grabbed->position);
        return true;
    }

    void RopeEditSession::Update(Scene& scene, Vec2 point) {
        if (!CanContinue(&scene)) {
            return;
        }
        // A press that has not moved is no edit: the offset keeps its bits
        const Optional<Vec3> dragged = point == _press ? Optional<Vec3>(_before) : DragRopeHandle(*_component, _end, _before, point + _grip, _pathBuffer);
        Apply(dragged);
    }

    void RopeEditSession::Write(const Vec3& offset) {
        RopePin pin = _end == RopeEnd::Start ? _component->GetStart() : _component->GetEnd();
        pin.offset = offset;
        if (_end == RopeEnd::Start) {
            _component->SetStart(pin);
        } else {
            _component->SetEnd(pin);
        }
    }

    void RopeEditSession::EmitEdit(RopeEditPhase phase, const Scene* scene, SceneNode* node, RopeComponent* component, const Vec3& before, const Vec3& after) {
        RopeEditEvent::Emit(phase, scene, node, component, _end, before, after);
    }

}  // namespace BECore
