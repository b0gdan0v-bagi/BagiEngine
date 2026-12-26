#include "MotionBatches.h"

#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <cstring>

namespace BECore {

    namespace {

        bool SameBytes(Span<const Mat4> a, Span<const Mat4> b) {
            return a.empty() || std::memcmp(a.data(), b.data(), a.size_bytes()) == 0;
        }

    }  // namespace

    uint32_t MotionBatches::FindDraw(Mesh& mesh, bool doubleSided) {
        const auto matches = [&](const MotionBatch& draw) { return draw.mesh == &mesh && draw.doubleSided == doubleSided; };
        if (_lastDraw < _draws.size() && matches(_draws[_lastDraw])) {
            return _lastDraw;
        }
        for (_lastDraw = 0; _lastDraw < _draws.size(); ++_lastDraw) {
            if (matches(_draws[_lastDraw])) {
                return _lastDraw;
            }
        }
        _draws.push_back(MotionBatch{.mesh = &mesh, .doubleSided = doubleSided, .skinned = mesh.JointCount() != 0});
        return _lastDraw;
    }

    uint32_t MotionBatches::CopyPose(Span<const Mat4> pose, CopiedPose& copied) {
        if (pose.data() != copied.source || pose.size() != copied.count) {
            copied = {pose.data(), pose.size(), static_cast<uint32_t>(_joints.size())};
            _joints.insert(_joints.end(), pose.begin(), pose.end());
        }
        return copied.first;
    }

    void MotionBatches::Build(Span<const MeshInstance> instances, Span<const uint8_t> visibility, MotionHistory& history) {
        BE_PROFILE_SCOPE("MotionBatches::Build");
        ASSERT(visibility.empty() || visibility.size() == instances.size(), "MotionBatches: the visibility is per instance");
        _gathered.clear();
        _draws.clear();
        _joints.clear();
        _lastDraw = 0;
        CopiedPose now;
        CopiedPose before;
        size_t named = 0;
        size_t namedJoints = 0;
        for (size_t i = 0; i < instances.size(); ++i) {
            const MeshInstance& instance = instances[i];
            if (instance.motionId == 0 || instance.mesh == nullptr) {
                continue;
            }
            const Span<const Mat4> joints = instance.mesh->JointCount() != 0 ? instance.joints : Span<const Mat4>{};
            ++named;
            namedJoints += joints.size();
            const Optional<MotionHistory::Previous> previous = history.Find(instance.motionId);
            history.Record(instance.motionId, instance.model, joints);
            if (!previous || previous->joints.size() != joints.size()) {
                continue;
            }
            if (std::memcmp(instance.model.Data(), previous->model.Data(), sizeof(Mat4)) == 0 && SameBytes(joints, previous->joints)) {
                continue;
            }
            if (!visibility.empty() && (visibility[i] & kDrawnInPicture) == 0) {
                continue;
            }
            const uint32_t draw = FindDraw(*instance.mesh, instance.material.doubleSided);
            MotionInstanceData data{instance.model, previous->model, {}};
            if (!joints.empty()) {
                data.poses.x = static_cast<float>(CopyPose(joints, now));
                data.poses.y = static_cast<float>(CopyPose(previous->joints, before));
            }
            _gathered.push_back({draw, data});
            ++_draws[draw].instanceCount;
        }

        uint32_t first = 0;
        for (MotionBatch& draw : _draws) {
            draw.firstInstance = first;
            first += draw.instanceCount;
            draw.instanceCount = 0;
        }
        _data.resize(_gathered.size());
        for (const Gathered& moved : _gathered) {
            MotionBatch& draw = _draws[moved.draw];
            _data[draw.firstInstance + draw.instanceCount++] = moved.data;
        }
        // Room for every named instance to move at once, so that one that starts to later asks for nothing
        _gathered.reserve(named);
        _data.reserve(named);
        _draws.reserve(named);
        _joints.reserve(2 * namedJoints);
    }

}  // namespace BECore
