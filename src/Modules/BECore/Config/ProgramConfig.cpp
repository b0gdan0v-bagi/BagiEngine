#include "ProgramConfig.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The file of the config @p name at the top of @p layer, `<name>.xml` else `<name>.bin`
        Optional<Path> FindConfigFile(const Path& layer, PoolString name) {
            for (const StringView extension : {StringView(".xml"), StringView(".bin")}) {
                Path file = layer / Format("{}{}", name.ToStringView(), extension);
                if (GetFileInfo(file)) {
                    return file;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    bool IsProjectConfig(const ConfigManager& configs, PoolString name) {
        const FileSystem& files = configs.GetFileSystem();
        const Path& project = files.GetProjectFolder();
        if (project.Empty()) {
            return false;
        }
        const Vector<Path> layers = files.GetMountLayers(MountPoints::config);
        return configs.GetConfigFilePath(name).IsUnder(project) ||
               eastl::any_of(layers.begin(), layers.end(), [&](const Path& layer) { return layer.IsUnder(project) && FindConfigFile(layer, name).has_value(); });
    }

    UniquePtr<IDeserializer> OpenProgramConfig(const ConfigManager& configs, PoolString name) {
        const FileSystem& files = configs.GetFileSystem();
        const Path& project = files.GetProjectFolder();
        const Vector<Path> layers = files.GetMountLayers(MountPoints::config);
        for (auto layer = layers.rbegin(); layer != layers.rend(); ++layer) {
            if (!project.Empty() && layer->IsUnder(project)) {
                continue;
            }
            const Optional<Path> file = FindConfigFile(*layer, name);
            if (!file) {
                continue;
            }
            auto opened = OpenDeserializerOfFile(*file, ConfigManager::IsStrictLayout());
            if (!opened) {
                LOG_WARNING("Config '{}': {}", name.ToStringView(), opened.error());
                return nullptr;
            }
            (*opened)->SetDiagnostics(ConfigManager::GetDiagnostics());
            return std::move(*opened);
        }
        return nullptr;
    }

}  // namespace BECore
