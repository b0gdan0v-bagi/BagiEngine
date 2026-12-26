#include "MotionHistory.h"

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    void MotionHistory::Begin(TemporalStep step) {
        if (step == TemporalStep::Commit) {
            _previous.entries.swap(_current.entries);
            _previous.joints.swap(_current.joints);
        } else if (step == TemporalStep::Drop) {
            _previous.entries.clear();
            _previous.joints.clear();
        }
        _current.entries.clear();
        _current.joints.clear();
        _lastPose = {};
        _byId.clear();
        _byId.reserve(_previous.entries.size());
    }

    void MotionHistory::Record(uint64_t id, const Mat4& model, Span<const Mat4> joints) {
        Entry entry{id, model, 0, static_cast<uint32_t>(joints.size())};
        if (!joints.empty()) {
            if (joints.data() != _lastPose.data() || joints.size() != _lastPose.size()) {
                _lastPose = joints;
                _lastPoseAt = static_cast<uint32_t>(_current.joints.size());
                _current.joints.insert(_current.joints.end(), joints.begin(), joints.end());
            }
            entry.firstJoint = _lastPoseAt;
        }
        _current.entries.push_back(entry);
    }

    const MotionHistory::Entry* MotionHistory::FindEntry(uint64_t id) {
        const size_t place = _current.entries.size();
        if (place < _previous.entries.size() && _previous.entries[place].id == id) {
            return &_previous.entries[place];
        }
        if (_byId.empty()) {
            for (uint32_t i = 0; i < _previous.entries.size(); ++i) {
                _byId.push_back(i);
            }
            eastl::sort(_byId.begin(), _byId.end(), [this](uint32_t a, uint32_t b) { return _previous.entries[a].id < _previous.entries[b].id; });
        }
        const auto found = eastl::lower_bound(_byId.begin(), _byId.end(), id, [this](uint32_t index, uint64_t wanted) { return _previous.entries[index].id < wanted; });
        if (found == _byId.end() || _previous.entries[*found].id != id) {
            return nullptr;
        }
        return &_previous.entries[*found];
    }

    Optional<MotionHistory::Previous> MotionHistory::Find(uint64_t id) {
        const Entry* const entry = FindEntry(id);
        if (entry == nullptr) {
            return std::nullopt;
        }
        return Previous{entry->model, Span<const Mat4>{_previous.joints.data() + entry->firstJoint, entry->jointCount}};
    }

    void MotionHistory::ShiftOrigin(const Vec3& offset) {
        for (Moment* moment : {&_current, &_previous}) {
            for (Entry& entry : moment->entries) {
                entry.model(0, 3) -= offset.x;
                entry.model(1, 3) -= offset.y;
                entry.model(2, 3) -= offset.z;
            }
        }
    }

}  // namespace BECore
