#pragma once

#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore::Demo::Tests {

    /// The components of type T on @p node and below it, in tree order
    template <typename T>
    void CollectBelow(const SceneNode& node, Vector<IntrusivePtr<T>>& found) {
        if (auto component = node.GetComponent<T>()) {
            found.push_back(eastl::move(component));
        }
        for (const auto& child : node.GetChildren()) {
            CollectBelow<T>(*child, found);
        }
    }

    /// The direction of the brightest texel of level 0 of the cooked sky, by the sum of its channels
    inline Vec3 BrightestDirection(const EnvironmentData& sky) {
        constexpr size_t kChannels = 4;  // RGBA half floats
        float brightest = -1.0f;
        size_t at = 0;
        for (size_t texel = 0; texel < static_cast<size_t>(sky.width) * sky.height; ++texel) {
            const size_t first = texel * kChannels;
            const float sum = HalfToFloat(sky.texels[first]) + HalfToFloat(sky.texels[first + 1]) + HalfToFloat(sky.texels[first + 2]);
            if (sum > brightest) {
                brightest = sum;
                at = texel;
            }
        }
        const Vec2 uv{(static_cast<float>(at % sky.width) + 0.5f) / static_cast<float>(sky.width), (static_cast<float>(at / sky.width) + 0.5f) / static_cast<float>(sky.height)};
        return EquirectDirection(uv);
    }

}  // namespace BECore::Demo::Tests
