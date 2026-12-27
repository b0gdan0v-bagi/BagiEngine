#include "AssetReload.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelHotReload.h>
#include <BECore/Model/ModelLoader.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetBrowser/LoadedTerrains.h>

namespace BECore {

    namespace {

        void ForEachLoadedScene(FunctionRef<void(SceneNode& root)> visit) {
            if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
                for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                    visit(scene->GetRootNode());
                }
            }
        }

        void ReloadPicture(PoolString path) {
            ResourceManager& resources = CoreManager::GetResourceManager();
            const auto reloaded = resources.ReloadTexture(path);
            if (!reloaded) {
                LOG_WARNING("AssetReload: '{}' keeps its old picture: {}", path.ToStringView(), reloaded.error());
                return;
            }
            // Nothing cached may be a failed load that is remembered. A load on the way reads the file itself, and an eviction would hide it from a later change
            if (!*reloaded && !resources.IsTexturePending(path)) {
                resources.Evict(path.ToStringView());
            }
            // A renderer keeps the UVs it computed from the size at its load
            ForEachLoadedScene([path](SceneNode& root) { ReloadSpritesUsing(root, PoolString{}, path); });
        }

    }  // namespace

    void ReloadAsset(PoolString path) {
        const StringView text = path.ToStringView();
        ResourceManager& resources = CoreManager::GetResourceManager();
        const AssetKind kind = AssetKindOfName(text);
        if (CoreManager::GetFileSystem().Exists(text)) {
            if (text.ends_with(kModelFileSuffix)) {
                static_cast<void>(CoreManager::GetModelHotReload().Reload(path));  // a refusal is logged there
                return;
            }
            if (kind == AssetKind::Texture) {
                ReloadPicture(path);
                return;
            }
        }
        resources.Evict(text);
        if (kind == AssetKind::Sound) {
            ForEachLoadedScene([path](SceneNode& root) { ReloadAudioSourcesUsing(root, path); });
        } else if (kind == AssetKind::HeightMap) {
            ReloadLoadedTerrains(path);
        }
    }

}  // namespace BECore
