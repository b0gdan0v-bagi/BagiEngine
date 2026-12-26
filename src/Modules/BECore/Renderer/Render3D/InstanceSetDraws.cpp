#include "InstanceSetDraws.h"

#include <BECore/Renderer/Material/MaterialResource.h>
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

        /// Whether a shader of the material's own draws @p set: neither the wind nor a fade reaches it
        bool HasOwnShader(const InstanceSet& set) {
            return set.material.asset != nullptr && !set.material.asset->GetShader().Empty();
        }

        bool Sways(const InstanceSet& set, float windFactor) {
            return windFactor > 0.0f && !HasOwnShader(set) && std::any_of(set.groups.begin(), set.groups.end(), [](const InstanceGroup& group) { return group.sway > 0.0f; });
        }

        /// The borders @p set fades by, none for a set whose every copy is drawn
        Optional<LodFadeBorders> BordersOf(const InstanceSet& set, float tanHalfFovY) {
            if (!set.fade || HasOwnShader(set)) {
                return std::nullopt;
            }
            return MakeLodFadeBorders(*set.fade, tanHalfFovY);
        }

        /// Whether a copy of @p group, seen from @p from, may keep a pixel by @p borders. The roots of the copies are in its box as it is, not
        /// in the swayed one
        bool IsInRange(const InstanceGroup& group, const Vec3& from, const Optional<LodFadeBorders>& borders) {
            if (!borders) {
                return true;
            }
            const Aabb& box = group.bounds;
            const Vec3 nearest{std::clamp(from.x, box.min.x, box.max.x), std::clamp(from.y, box.min.y, box.max.y), std::clamp(from.z, box.min.z, box.max.z)};
            const Vec3 farthest{from.x - box.min.x > box.max.x - from.x ? box.min.x : box.max.x, from.y - box.min.y > box.max.y - from.y ? box.min.y : box.max.y,
                                from.z - box.min.z > box.max.z - from.z ? box.min.z : box.max.z};
            return CanLodFadeDraw(*borders, (nearest - from).Length(), (farthest - from).Length(), group.minSize, group.maxSize);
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

    Aabb InstanceSetDraws::SwayedBounds(const InstanceGroup& group, float windFactor) {
        const float reach = group.sway > 0.0f ? group.sway * windFactor : 0.0f;
        const Vec3 wider{reach, 0.0f, reach};
        return {group.bounds.min - wider, group.bounds.max + wider};
    }

    void InstanceSetDraws::AppendCasterBounds(Span<const InstanceSet> sets, const View& view, Vector<Optional<Aabb>>& casters) {
        for (const InstanceSet& set : sets) {
            if (!IsDrawable(set)) {
                continue;
            }
            const Optional<LodFadeBorders> borders = BordersOf(set, view.tanHalfFovY);
            for (const InstanceGroup& group : set.groups) {
                const Aabb bounds = SwayedBounds(group, view.windFactor);
                if (DrawnCount(group, set.density) != 0 && IsInRange(group, view.cameraPosition, borders) && IsWithin(bounds, view.cameraPosition, set.shadowDistance)) {
                    casters.push_back(bounds);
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
            InstanceBatch binding = InstanceBatches::BindingOf(*set.mesh, set.material);
            binding.sways = Sways(set, view.windFactor);
            const Optional<LodFadeBorders> borders = BordersOf(set, view.tanHalfFovY);
            binding.fades = borders.has_value();
            // The fade is in the surface shaders alone
            binding.surface = binding.surface || binding.fades;
            _bindings.push_back(binding);
            for (const InstanceGroup& group : set.groups) {
                const uint32_t count = DrawnCount(group, set.density);
                if (count == 0 || !IsInRange(group, view.cameraPosition, borders)) {
                    continue;
                }
                const InstanceSetDraw draw{i, group.first, count, borders.value_or(LodFadeBorders{}), group.sway > 0.0f && !HasOwnShader(set)};
                const Aabb bounds = SwayedBounds(group, view.windFactor);
                if (!view.camera || view.camera->Intersects(bounds)) {
                    _lit.push_back(draw);
                    _drawn += count;
                } else {
                    _culled += count;
                }
                if (!view.shadow) {
                    continue;
                }
                if (IsWithin(bounds, view.cameraPosition, set.shadowDistance) && isInLight(bounds)) {
                    _shadow.push_back(draw);
                } else {
                    _culledShadow += count;
                }
            }
        }
    }

}  // namespace BECore
