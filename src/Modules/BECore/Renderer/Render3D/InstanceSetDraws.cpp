#include "InstanceSetDraws.h"

#include <cmath>

namespace BECore {

    namespace {

        /// Whether the nearest point of @p box is within @p distance of @p from; never for a distance of 0 or less, a NaN or a box with one
        bool IsWithin(const Aabb& box, const Vec3& from, float distance) {
            if (!(distance > 0.0f)) {
                return false;
            }
            const Vec3 nearest{std::clamp(from.x, box.min.x, box.max.x), std::clamp(from.y, box.min.y, box.max.y), std::clamp(from.z, box.min.z, box.max.z)};
            return (nearest - from).LengthSquared() <= distance * distance;
        }

    }  // namespace

    bool InstanceSetDraws::IsDrawable(const InstanceSet& set) {
        return set.mesh != nullptr && set.mesh->JointCount() == 0 && set.instances != nullptr && !set.groups.empty();
    }

    uint32_t InstanceSetDraws::DrawnCount(const InstanceGroup& group, float density) {
        const double share = std::isnan(density) ? 1.0 : std::clamp(static_cast<double>(density), 0.0, 1.0);
        const double count = std::floor(share * group.count + group.phase);
        return static_cast<uint32_t>(std::clamp(count, 0.0, static_cast<double>(group.count)));
    }

    void InstanceSetDraws::AppendCasterBounds(Span<const InstanceSet> sets, const Vec3& cameraPosition, Vector<Optional<Aabb>>& casters) {
        for (const InstanceSet& set : sets) {
            if (!IsDrawable(set)) {
                continue;
            }
            for (const InstanceGroup& group : set.groups) {
                if (DrawnCount(group, set.density) != 0 && IsWithin(group.bounds, cameraPosition, set.shadowDistance)) {
                    casters.push_back(group.bounds);
                }
            }
        }
    }

    void InstanceSetDraws::Build(Span<const InstanceSet> sets, const View& view) {
        _lit.clear();
        _shadow.clear();
        _bindings.clear();
        _drawn = 0;
        _culled = 0;
        _culledShadow = 0;
        if (sets.empty()) {
            return;
        }
        BE_PROFILE_SCOPE("InstanceSetDraws::Build");
        const auto isInLight = [&view](const Aabb& box) { return !view.camera || std::any_of(view.light.begin(), view.light.end(), [&box](const Frustum& light) { return light.Intersects(box); }); };
        for (uint32_t i = 0; i < sets.size(); ++i) {
            const InstanceSet& set = sets[i];
            if (!IsDrawable(set)) {
                _bindings.push_back({});
                continue;
            }
            _bindings.push_back(InstanceBatches::BindingOf(*set.mesh, set.material));
            for (const InstanceGroup& group : set.groups) {
                const uint32_t count = DrawnCount(group, set.density);
                if (count == 0) {
                    continue;
                }
                const InstanceSetDraw draw{i, group.first, count};
                if (!view.camera || view.camera->Intersects(group.bounds)) {
                    _lit.push_back(draw);
                    _drawn += count;
                } else {
                    _culled += count;
                }
                if (!view.shadow) {
                    continue;
                }
                if (IsWithin(group.bounds, view.cameraPosition, set.shadowDistance) && isInLight(group.bounds)) {
                    _shadow.push_back(draw);
                } else {
                    _culledShadow += count;
                }
            }
        }
    }

}  // namespace BECore
