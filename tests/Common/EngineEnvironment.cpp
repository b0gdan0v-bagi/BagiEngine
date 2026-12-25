#include "EngineEnvironment.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/RemoteContent.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scene/SceneManager.h>

namespace BECore::Tests {

    namespace {

        bool g_coreServicesUp = false;

    }  // namespace

    void EngineEnvironment::SetUp() {
        _assertBridge.Install();
    }

    void EngineEnvironment::TearDown() {
        if (g_coreServicesUp) {
            CoreManager::GetInstance().OnTestEnvironmentDeinit(PassKey<EngineEnvironment>{});
            g_coreServicesUp = false;
        }
    }

    void EngineEnvironment::EnsureCoreServices() {
        if (g_coreServicesUp) {
            return;
        }
        // The working directory is inside whichever repository builds the tests: pin the engine's config/ and assets/
        CoreManager::GetFileSystem().AddContentRoot(BagiContentRoots::kEngine);
        CoreManager::GetInstance().OnTestEnvironmentInit(PassKey<EngineEnvironment>{});
        g_coreServicesUp = true;
    }

    void EngineEnvironment::UseSceneManager(IntrusivePtr<SceneManager> manager) {
        CoreManager::GetInstance().SetSceneManagerForTest(std::move(manager), PassKey<EngineEnvironment>{});
    }

    UniquePtr<ConfigManager> EngineEnvironment::UseConfigManager(UniquePtr<ConfigManager> manager) {
        return CoreManager::GetInstance().SwapConfigManagerForTest(std::move(manager), PassKey<EngineEnvironment>{});
    }

    UniquePtr<ScriptStore> EngineEnvironment::UseScriptStore(UniquePtr<ScriptStore> store) {
        return CoreManager::GetInstance().SwapScriptStoreForTest(std::move(store), PassKey<EngineEnvironment>{});
    }

    UniquePtr<RemoteContent> EngineEnvironment::UseRemoteContent(UniquePtr<RemoteContent> content) {
        return CoreManager::GetInstance().SwapRemoteContentForTest(std::move(content), PassKey<EngineEnvironment>{});
    }

    void EngineEnvironment::UpdateGame(FrameKind kind) {
        CoreManager::GetInstance().UpdateGameForTest(kind, PassKey<EngineEnvironment>{});
    }

}  // namespace BECore::Tests
