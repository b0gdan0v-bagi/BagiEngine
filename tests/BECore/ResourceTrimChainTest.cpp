#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/AssetProbe.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>

namespace BECore::Tests {

    /// Resources that keep one another, as a material keeps its textures, in a manager of their own
    class ResourceTrimChainTest : public ::testing::Test {
    protected:
        static constexpr uint64_t kMegabyte = 1024 * 1024;

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _deaths.clock = &_renderer->waitIdleCalls;
        }

        void TearDown() override {
            CoreManager::GetRendererManager().SetRenderer({});
        }

        /// Stores a resource that keeps @p holds; the returned handle is the only one outside the cache
        IntrusivePtr<IResource> Store(PoolString path, uint64_t bytes, IntrusivePtr<IResource> holds = {}) {
            IntrusivePtr<ProbeResource> resource = New<ProbeResource>(path, ResourceState::Loaded, bytes, &_deaths);
            resource->holds = std::move(holds);
            _manager.Replace(path, resource);
            return resource;
        }

        [[nodiscard]] bool EveryDeathFollowedAGpuWait() const {
            return std::all_of(_deaths.at.begin(), _deaths.at.end(), [](uint32_t waits) { return waits > 0; });
        }

        ProbeDeaths _deaths;  // before the manager, whose resources write into it
        IntrusivePtr<RecordingRenderer> _renderer = New<RecordingRenderer>();
        ResourceManager _manager;
    };

    TEST_F(ResourceTrimChainTest, ABudgetTrimGoesOnToWhatTheDroppedResourceHeld) {
        LogRecorder log;
        AssetSettings settings = _manager.GetSettings();
        settings._budgetMB = 2;
        _manager.SetSettings(settings);

        Store("chain/material"_intern, 1, Store("chain/texture"_intern, 2 * kMegabyte));
        const IntrusivePtr<IResource> inUse = Store("chain/held"_intern, 2 * kMegabyte);
        _manager.Update();

        EXPECT_EQ(_manager.GetCache().GetCount(), 1u);
        EXPECT_TRUE(_manager.GetCache().Contains("chain/held"_intern));
        EXPECT_EQ(_deaths.at.size(), 2u);
        EXPECT_TRUE(EveryDeathFollowedAGpuWait());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"over the budget"}), 0u) << "what is in use fits";
    }

    TEST_F(ResourceTrimChainTest, TrimCacheDropsAWholeChain) {
        // Long enough that one walk of the cache cannot meet every holder before what it holds by chance
        const PoolString paths[] = {"chain/0"_intern, "chain/1"_intern, "chain/2"_intern, "chain/3"_intern, "chain/4"_intern, "chain/5"_intern, "chain/6"_intern, "chain/7"_intern};
        IntrusivePtr<IResource> next;
        for (const PoolString path : paths) {
            next = Store(path, 1, std::move(next));
        }
        next = {};

        EXPECT_EQ(_manager.TrimCache(), std::size(paths));
        EXPECT_EQ(_manager.GetCache().GetCount(), 0u);
        EXPECT_EQ(_deaths.at.size(), std::size(paths));
        EXPECT_TRUE(EveryDeathFollowedAGpuWait());
    }

}  // namespace BECore::Tests
