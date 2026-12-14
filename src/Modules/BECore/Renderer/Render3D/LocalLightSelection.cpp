#include "LocalLightSelection.h"

#include <EASTL/sort.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        /// The least difference of the cosines of a spot's two half angles
        constexpr float kMinConeSpread = 0.001f;
        constexpr float kHalf = 0.5f;

        float CosineOfHalf(float fullAngleRadians) {
            return std::cos(std::clamp(fullAngleRadians, 0.0f, 2.0f * std::numbers::pi_v<float>) * kHalf);
        }

        float BrightnessOf(const LocalLight& light) {
            const Vec4 linear = ColorToLinear(light.color);
            return std::max({linear.x, linear.y, linear.z}) * light.intensity;
        }

        /// The squared distance from @p point to the nearest point of @p box
        float DistanceSquaredToBox(const Vec3& point, const Aabb& box) {
            const Vec3 nearest{std::clamp(point.x, box.min.x, box.max.x), std::clamp(point.y, box.min.y, box.max.y), std::clamp(point.z, box.min.z, box.max.z)};
            return (point - nearest).LengthSquared();
        }

        float InverseSquare(float range) {
            return 1.0f / (range * range);
        }

    }  // namespace

    LocalLightData ToLocalLightData(const LocalLight& light) {
        const Vec4 linear = ColorToLinear(light.color);
        Vec3 axis;
        float scale = 0.0f;
        float offset = 1.0f;
        if (light.cone) {
            axis = light.cone->direction.Normalized();
            const float cosOuter = CosineOfHalf(light.cone->outerAngleRadians);
            scale = 1.0f / std::max(CosineOfHalf(light.cone->innerAngleRadians) - cosOuter, kMinConeSpread);
            offset = -cosOuter * scale;
        }
        return {Vec4{light.position, InverseSquare(light.range)}, Vec4{linear.XYZ() * light.intensity, offset}, Vec4{axis, scale}};
    }

    void LocalLightSelection::ChoosePicture(Span<const LocalLight> lights, const Frustum& view, const Vec3& eye) {
        _candidates.clear();
        for (uint32_t i = 0; i < lights.size(); ++i) {
            const LocalLight& light = lights[i];
            const float brightness = BrightnessOf(light);
            // Negated comparisons, so that a NaN leaves the light out
            if (!(brightness > 0.0f) || !(light.range > 0.0f) || !view.Intersects(light.position, light.range)) {
                continue;
            }
            _candidates.push_back(Candidate{i, std::max((light.position - eye).Length() - light.range, 0.0f), brightness});
        }

        _dropped = 0;
        if (_candidates.size() > kMaxLocalLights) {
            _dropped = static_cast<uint32_t>(_candidates.size()) - kMaxLocalLights;
            eastl::sort(_candidates.begin(), _candidates.end(), [](const Candidate& a, const Candidate& b) {
                if (a.distance != b.distance) {
                    return a.distance < b.distance;
                }
                if (a.brightness != b.brightness) {
                    return a.brightness > b.brightness;
                }
                return a.index < b.index;
            });
            _candidates.resize(kMaxLocalLights);
            eastl::sort(_candidates.begin(), _candidates.end(), [](const Candidate& a, const Candidate& b) { return a.index < b.index; });
        }

        _count = static_cast<uint32_t>(_candidates.size());
        _limited = 0;
        for (uint32_t i = 0; i < _count; ++i) {
            const LocalLight& light = lights[_candidates[i].index];
            _data[i] = ToLocalLightData(light);
            _reach[i] = Reach{light.position, light.range, _candidates[i].brightness};
        }
    }

    ObjectLights LocalLightSelection::ChooseForBox(const Aabb& box) {
        Array<Scored, kMaxLocalLights> scored;
        uint32_t count = 0;
        for (uint32_t i = 0; i < _count; ++i) {
            const Reach& light = _reach[i];
            const float distanceSquared = DistanceSquaredToBox(light.position, box);
            if (distanceSquared < light.range * light.range) {
                scored[count++] = Scored{light.brightness * LocalLightFalloff(distanceSquared, InverseSquare(light.range)), static_cast<uint8_t>(i)};
            }
        }
        return Take({scored.data(), count});
    }

    ObjectLights LocalLightSelection::ChooseAt(const Vec3& origin) {
        Array<Scored, kMaxLocalLights> scored;
        for (uint32_t i = 0; i < _count; ++i) {
            const Reach& light = _reach[i];
            const float distanceSquared = (light.position - origin).LengthSquared();
            scored[i] = Scored{light.brightness * LocalLightFalloff(distanceSquared, InverseSquare(light.range)), static_cast<uint8_t>(i)};
        }
        return Take({scored.data(), _count});
    }

    ObjectLights LocalLightSelection::Take(Span<Scored> scored) {
        uint32_t count = static_cast<uint32_t>(scored.size());
        if (count > kMaxLightsPerObject) {
            ++_limited;
            eastl::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
                if (a.contribution != b.contribution) {
                    return a.contribution > b.contribution;
                }
                return a.index < b.index;
            });
            count = kMaxLightsPerObject;
        }
        Array<uint8_t, kMaxLightsPerObject> indices{};
        for (uint32_t i = 0; i < count; ++i) {
            indices[i] = scored[i].index;
        }
        // In the order of the picture's lights, so that the same set is the same data
        eastl::sort(indices.begin(), indices.begin() + count);
        return PackObjectLights({indices.data(), count});
    }

}  // namespace BECore
