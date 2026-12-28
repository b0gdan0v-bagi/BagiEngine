#include "EnvironmentTexture.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Environment/EnvironmentPair.h>
#include <BECore/Renderer/IRenderer.h>

namespace BECore {

    namespace {

        /// The data of the cooked file beside the source @p sourcePath, or why there is none
        std::expected<EnvironmentData, String> ReadCookedEnvironment(PoolString sourcePath) {
            const String cookedPath = CookedEnvironmentPath(sourcePath.ToStringView());
            const Path realPath = CoreManager::GetFileSystem().ResolveContentPath(cookedPath);
            if (realPath.Empty()) {
                return std::unexpected(Format("the environment '{}' has no cooked file '{}': run BagiTextureCook on the content roots", sourcePath.ToStringView(), cookedPath));
            }
            const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(realPath, kMaxEnvironmentFileBytes);
            if (!bytes) {
                return std::unexpected(Format("the environment '{}' cannot be read from '{}': {}", sourcePath.ToStringView(), cookedPath, bytes.error()));
            }
            std::expected<EnvironmentData, String> data = ReadEnvironmentFile({bytes->data(), bytes->size()});
            if (!data) {
                return std::unexpected(Format("the cooked file '{}' of the environment '{}' is refused: {}", cookedPath, sourcePath.ToStringView(), data.error()));
            }
            return data;
        }

    }  // namespace

    std::expected<Environment3D, String> LoadEnvironmentTexture(IRenderer& renderer, PoolString sourcePath) {
        const std::expected<EnvironmentData, String> data = ReadCookedEnvironment(sourcePath);
        if (!data) {
            return std::unexpected(data.error());
        }
        Environment3D environment;
        environment.specular = renderer.CreateHdrTexture(data->AsHdrImage());
        if (!environment.specular) {
            return std::unexpected(Format("the renderer made no texture of the environment '{}'", sourcePath.ToStringView()));
        }
        environment.irradiance = data->irradiance;
        environment.levelCount = data->levelCount;
        return environment;
    }

    std::expected<Environment3D, String> LoadEnvironmentPairTexture(IRenderer& renderer, PoolString firstPath, PoolString secondPath) {
        const std::expected<EnvironmentData, String> first = ReadCookedEnvironment(firstPath);
        if (!first) {
            return std::unexpected(first.error());
        }
        const std::expected<EnvironmentData, String> second = ReadCookedEnvironment(secondPath);
        if (!second) {
            return std::unexpected(second.error());
        }
        const std::expected<EnvironmentPair, String> pair = MakeEnvironmentPair(*first, *second);
        if (!pair) {
            return std::unexpected(Format("the environments '{}' and '{}' cannot be blended: {}", firstPath.ToStringView(), secondPath.ToStringView(), pair.error()));
        }
        Environment3D environment;
        environment.specular = renderer.CreateHdrTexture(pair->AsHdrImage());
        if (!environment.specular) {
            return std::unexpected(Format("the renderer made no texture of the environments '{}' and '{}'", firstPath.ToStringView(), secondPath.ToStringView()));
        }
        environment.irradiance = first->irradiance;
        environment.levelCount = first->levelCount;
        environment.blend = EnvironmentBlend3D{second->irradiance, 0.0f};
        return environment;
    }

}  // namespace BECore
