#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Types/Types.h>
#include <Common/AssertBridge.h>
#include <gtest/gtest.h>

// Defined by the generated source of BagiEngineTestSupport (be_link_content_roots): no ordinary source names the checkout path
namespace BagiContentRoots {
    extern const char* const kEngine;
}  // namespace BagiContentRoots

namespace BECore {

    class ConfigManager;
    class RemoteContent;
    class SceneManager;
    class ScriptStore;

}  // namespace BECore

namespace BECore::Tests {

    /**
     * @brief Global gtest environment of the engine test executable.
     *
     * SetUp() routes engine assertion failures to gtest (AssertBridge). The engine services themselves
     * (FileSystem, TaskManager, ConfigManager, Logger, ResourceManager) are brought up lazily by
     * EnsureCoreServices(), so pure-logic tests do not read config/ or write engine.log.
     */
    class EngineEnvironment : public ::testing::Environment {
    public:
        void SetUp() override;
        void TearDown() override;

        /// Brings the engine core services up on the first call; later calls do nothing.
        /// Needs the working directory to be inside the repository (FileSystem looks for config/ upwards from it).
        static void EnsureCoreServices();

        /// Makes @p manager the scene manager of CoreManager::GetSceneManager() until it is called again, for a test of a component that switches scenes. Call it with an empty
        /// pointer in TearDown, before the manager is released.
        static void UseSceneManager(IntrusivePtr<SceneManager> manager);

        /// Makes @p manager the one `CoreManager::GetConfigManager()` answers with and returns the one it replaced, which the test hands back the same
        /// way in `TearDown`; the engine's own configs are not in @p manager unless the test mounts them
        static UniquePtr<ConfigManager> UseConfigManager(UniquePtr<ConfigManager> manager);

        /// UseConfigManager() for the store of `bagi.store`: the engine's own lives in memory, so a test of what reaches a file brings one with a folder
        static UniquePtr<ScriptStore> UseScriptStore(UniquePtr<ScriptStore> store);

        /// UseConfigManager() for the files a web page downloads: a test brings an index and a backend of its own
        static UniquePtr<RemoteContent> UseRemoteContent(UniquePtr<RemoteContent> content);

        /// The part of a game frame that a pause skips (the game time of the tasks, the tasks, the tweens, the scene update; nothing for FrameKind::Held), on the scene
        /// manager given to UseSceneManager. The window, the widgets and the drawing are not part of it
        static void UpdateGame(FrameKind kind);

    private:
        AssertBridge _assertBridge;
    };

}  // namespace BECore::Tests
