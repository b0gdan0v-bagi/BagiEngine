#include "EnvironmentTexture.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/IRenderer.h>

namespace BECore {

    std::expected<Environment3D, String> LoadEnvironmentTexture(IRenderer& renderer, PoolString sourcePath) {
        const String cookedPath = CookedEnvironmentPath(sourcePath.ToStringView());
        const Path realPath = CoreManager::GetFileSystem().ResolvePath(cookedPath);
        if (realPath.Empty()) {
            return std::unexpected(Format("the environment '{}' has no cooked file '{}': run BagiTextureCook on the content roots", sourcePath.ToStringView(), cookedPath));
        }
        const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(realPath, kMaxEnvironmentFileBytes);
        if (!bytes) {
            return std::unexpected(Format("the environment '{}' cannot be read from '{}': {}", sourcePath.ToStringView(), cookedPath, bytes.error()));
        }
        const std::expected<EnvironmentData, String> data = ReadEnvironmentFile({bytes->data(), bytes->size()});
        if (!data) {
            return std::unexpected(Format("the cooked file '{}' of the environment '{}' is refused: {}", cookedPath, sourcePath.ToStringView(), data.error()));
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

}  // namespace BECore
