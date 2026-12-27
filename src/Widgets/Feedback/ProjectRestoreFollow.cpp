#include "ProjectRestoreFollow.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIThemes.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetBrowser/AssetReload.h>

namespace BECore {

    namespace {

        constexpr StringView kScriptSuffix = ".luau";
        constexpr StringView kSceneFile = "config/SceneConfig.xml";
        constexpr StringView kNodeFolder = "config/nodes";
        constexpr StringView kStringsConfig = "UIStrings";
        constexpr StringView kThemesConfig = "UIThemes";

        bool IsAsset(StringView path) {
            return PathIsUnder(path, PoolString(MountPoints::assets).ToStringView());
        }

        bool IsTextureLibrary(StringView path) {
            return PathIsUnder(path, PoolString(MountPoints::config).ToStringView()) && PathStem(path) == PoolString(ConfigNames::textureLibrary).ToStringView();
        }

        /// The services that hold a copy of a config and do not listen for its change
        void TakeInHeldConfig(StringView path) {
            const StringView name = PathStem(path);
            if (name == kStringsConfig) {
                CoreManager::GetUIStrings().Initialize();
            } else if (name == kThemesConfig) {
                CoreManager::GetUIThemes().Initialize();
            }
        }

    }  // namespace

    std::expected<void, String> TakeInRestoredFiles(ControlService& service, Span<const String> written, Span<const String> removed) {
        const bool watched = CoreManager::GetFileWatcher().IsRunning();
        bool scripts = false;
        bool scenes = false;
        bool sceneFile = false;
        Vector<StringView> paths;
        paths.reserve(written.size() + removed.size());
        for (const Span<const String> list : {written, removed}) {
            for (const String& path : list) {
                paths.push_back(path);
            }
        }

        ConfigManager& configs = CoreManager::GetConfigManager();
        // The sprite library first: a reloaded picture has its sprites read their rects and mips from it
        for (const StringView path : paths) {
            if (IsTextureLibrary(path)) {
                configs.TakeInFile(path);
                CoreManager::GetTextureLibrary().Initialize();  // a save of the library writes what it holds
            }
        }
        // Then assets before the other configs, and both before the scenes, which load them
        for (const StringView path : paths) {
            if (path.ends_with(kScriptSuffix)) {
                scripts = true;
            } else if (IsAsset(path)) {
                configs.TakeInFile(path);  // a content root document is a config too
                ReloadAsset(PoolString::Intern(path));
                scenes = scenes || !watched;  // without a watch nothing rebuilds what shows a screen or a material
            }
        }
        for (const String& path : removed) {
            if (IsAsset(path)) {
                AssetMovedEvent::Emit(PoolString::Intern(path), PoolString());
            }
        }
        for (const StringView path : paths) {
            if (!PathIsUnder(path, PoolString(MountPoints::config).ToStringView()) || IsTextureLibrary(path)) {
                continue;
            }
            configs.TakeInFile(path);
            TakeInHeldConfig(path);
            sceneFile = sceneFile || path == kSceneFile;
            scenes = scenes || path == kSceneFile || PathIsUnder(path, kNodeFolder);
        }

        if (scripts) {
            service.Post(R"({"id":0,"method":"script_reload"})", [](const String&) {});
        }
        std::expected<void, String> taken;
        if (scenes) {
            if (SceneManager* const manager = CoreManager::FindSceneManager(); manager != nullptr && !ReloadScenesFromConfig(*manager)) {
                if (sceneFile) {
                    taken = std::unexpected("{} of the point gives no scene"_format(kSceneFile));
                } else {
                    LOG_WARNING("Project history: {} gives no scene, the scenes are as before the restore", kSceneFile);
                }
            }
        }
        // Whatever else watches a file is told now and not after the settle window
        CoreManager::GetFileWatcher().Apply(Span<const StringView>(paths.data(), paths.size()));
        return taken;
    }

}  // namespace BECore
