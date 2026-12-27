#pragma once

#include <BECore/Renderer/Environment/EnvironmentBake.h>
#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Types/Types.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    inline constexpr uint32_t kEnvironmentFileWidth = 16;
    inline constexpr uint32_t kEnvironmentFileHeight = 8;
    inline constexpr uint32_t kEnvironmentFileLevels = 2;

    /// The bytes of a cooked environment of a small two-colour sky: what `BagiTextureCook` writes beside an image, made by the bake and the writer.
    /// @p width is that of the sky, twice its height
    inline Vector<uint8_t> MakeEnvironmentFileBytes(const Vec3& above = {0.2f, 0.4f, 0.8f}, const Vec3& below = {0.5f, 0.3f, 0.1f}, uint32_t width = kEnvironmentFileWidth) {
        const uint32_t height = width / 2;
        EnvironmentSource source{width, height, {}};
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                source.texels.push_back(y < height / 2 ? above : below);
            }
        }
        const std::expected<EnvironmentData, String> baked = BakeEnvironment(source, BakeOptions{width, kEnvironmentFileLevels});
        if (!baked) {
            ADD_FAILURE() << "the bake failed: " << baked.error().c_str();
            return {};
        }
        return WriteEnvironmentFile(*baked, "environment file test key");
    }

}  // namespace BECore::Tests
