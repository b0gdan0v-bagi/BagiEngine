#include "ProjectRestoreFollow.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelHotReload.h>
#include <BECore/Model/ModelLoader.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIThemes.h>
#include <Widgets/AssetBrowser/AssetEvents.h>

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

        /// A cached picture or model takes the new file in place, so its holders show it; anything else is read again by its next load
        void TakeInAsset(StringView path) {
            ResourceManager& resources = CoreManager::GetResourceManager();
            if (CoreManager::GetFileSystem().Exists(path)) {
                const PoolString key = PoolString::Intern(path);
                if (path.ends_with(kModelFileSuffix)) {
                    static_cast<void>(CoreManager::GetModelHotReload().Reload(key));  // a refusal is logged there and the last model stays
                    return;
                }
                if (const auto reloaded = resources.ReloadTexture(key); !reloaded || *reloaded) {
                    return;
                }
            }
            resources.Evict(path);
        }

        /// The services that hold a copy of a config and do not listen for its change
        void TakeInHeldConfig(StringView path) {
            const StringView name = PathStem(path);
            if (name == PoolString(ConfigNames::textureLibrary).ToStringView()) {
                CoreManager::GetTextureLibrary().Initialize();  // a save of the library writes what it holds
            } else if (name == kStringsConfig) {
                CoreManager::GetUIStrings().Initialize();
            } else if (name == kThemesConfig) {
                CoreManager::GetUIThemes().Initialize();
            }
        }

    }  // namespace

    void TakeInRestoredFiles(ControlService& service, Span<const String> written, Span<const String> removed) {
        const bool watched = CoreManager::GetFileWatcher().IsRunning();
        bool scripts = false;
        bool scenes = false;
        Vector<StringView> paths;
        paths.reserve(written.size() + removed.size());
        for (const Span<const String> list : {written, removed}) {
            for (const String& path : list) {
                paths.push_back(path);
            }
        }

        // Assets before configs, and both before the scenes, which load them
        for (const StringView path : paths) {
            if (path.ends_with(kScriptSuffix)) {
                scripts = true;
            } else if (IsAsset(path)) {
                TakeInAsset(path);
                scenes = scenes || !watched;  // without a watch nothing rebuilds what shows a screen or a material
            }
        }
        for (const String& path : removed) {
            if (IsAsset(path)) {
                AssetMovedEvent::Emit(PoolString::Intern(path), PoolString());
            }
        }
        ConfigManager& configs = CoreManager::GetConfigManager();
        for (const StringView path : paths) {
            if (!PathIsUnder(path, PoolString(MountPoints::config).ToStringView())) {
                continue;
            }
            configs.TakeInFile(path);
            TakeInHeldConfig(path);
            scenes = scenes || path == kSceneFile || PathIsUnder(path, kNodeFolder);
        }

        if (scripts) {
            service.Post(R"({"id":0,"method":"script_reload"})", [](const String&) {});
        }
        if (scenes) {
            if (SceneManager* const manager = CoreManager::FindSceneManager(); manager != nullptr && !ReloadScenesFromConfig(*manager)) {
                LOG_WARNING("Project history: the restored {} gives no scene, restart the editor", kSceneFile);
            }
        }
        // Whatever else watches a file is told now and not after the settle window
        CoreManager::GetFileWatcher().Apply(Span<const StringView>(paths.data(), paths.size()));
    }

}  // namespace BECore
