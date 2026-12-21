#include <BECore/Application/ApplicationConfig.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/AssetProbe.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Wait.h>

namespace BECore::Tests {

    /// A manager of its own whose probe resources report a megabyte each, and a renderer that counts the waits for the GPU
    class ResourceBudgetTest : public ::testing::Test {
    protected:
        static constexpr uint64_t kResourceBytes = 1024 * 1024;

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
#if BE_SINGLE_THREAD
            GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _deaths.clock = &_renderer->waitIdleCalls;
            _jobs->deaths = &_deaths;
            _jobs->resourceBytes = kResourceBytes;
            _manager.RegisterLoader(_jobs);
        }

        // The pool tasks of a case refer to its loader, so none may be left behind
        void TearDown() override {
            EXPECT_TRUE(Drain());
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void SetBudget(uint32_t megabytes) {
            AssetSettings settings = _manager.GetSettings();
            settings._budgetMB = megabytes;
            _manager.SetSettings(settings);
        }

        /// Loads and lets go, so the cache alone holds it
        void Use(StringView path) {
            EXPECT_TRUE(_manager.Load<ProbeResource>(path));
        }

        [[nodiscard]] bool Drain() {
            return WaitUntil([this] {
                _manager.Update();
                return _manager.GetPendingCount() == 0;
            });
        }

        [[nodiscard]] bool Cached(StringView path) const {
            return _manager.GetCache().Contains(PoolString::Intern(path));
        }

        ProbeDeaths _deaths;  // before the manager, whose resources write into it
        IntrusivePtr<RecordingRenderer> _renderer = New<RecordingRenderer>();
        IntrusivePtr<JobProbeLoader> _jobs = New<JobProbeLoader>();
        ResourceManager _manager;
    };

    TEST_F(ResourceBudgetTest, TheLeastRecentlyUsedGoFirst) {
        SetBudget(3);
        Use("budget/a.jobprobe");
        Use("budget/b.jobprobe");
        Use("budget/c.jobprobe");
        _manager.Update();
        EXPECT_TRUE(_deaths.at.empty()) << "what fits stays";
        EXPECT_EQ(_renderer->waitIdleCalls, 0u);

        Use("budget/a.jobprobe");
        Use("budget/d.jobprobe");
        _manager.Update();

        EXPECT_TRUE(Cached("budget/a.jobprobe")) << "a use moves an entry to the back";
        EXPECT_FALSE(Cached("budget/b.jobprobe"));
        EXPECT_TRUE(Cached("budget/c.jobprobe"));
        EXPECT_TRUE(Cached("budget/d.jobprobe"));
        EXPECT_EQ(_deaths.at, (Vector<uint32_t>{1})) << "freed after a wait for the GPU";

        SetBudget(1);
        _manager.Update();
        EXPECT_EQ(_manager.GetCache().GetCount(), 1u) << "a lower budget applies without a new load";
        EXPECT_TRUE(Cached("budget/d.jobprobe"));
    }

    TEST_F(ResourceBudgetTest, WhatIsHeldStaysAndOverflowIsSaidOnce) {
        LogRecorder log;
        SetBudget(1);
        AssetGroup& group = _manager.GetGroup("level"_intern);
        group.Add("budget/grouped.jobprobe");
        const AsyncHandle<ProbeResource> requested = _manager.Request<ProbeResource>("budget/requested.jobprobe");
        ASSERT_TRUE(Drain());
        const ResourceHandle<ProbeResource> held = _manager.Load<ProbeResource>("budget/held.jobprobe");
        _manager.Update();
        Use("budget/idle.jobprobe");
        _manager.Update();

        EXPECT_TRUE(Cached("budget/grouped.jobprobe"));
        EXPECT_TRUE(Cached("budget/requested.jobprobe"));
        EXPECT_TRUE(Cached("budget/held.jobprobe"));
        EXPECT_FALSE(Cached("budget/idle.jobprobe"));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"over the budget"}), 1u);

        _manager.ReleaseGroup("level"_intern);
        _manager.Update();
        EXPECT_FALSE(Cached("budget/grouped.jobprobe"));
    }

    TEST_F(ResourceBudgetTest, NoBudgetKeepsEverythingAndAnEvictedPathLoadsAgain) {
        Use("budget/a.jobprobe");
        Use("budget/b.jobprobe");
        _manager.Update();
        EXPECT_EQ(_manager.GetCache().GetCount(), 2u);
        EXPECT_TRUE(_deaths.at.empty());

        SetBudget(1);
        _manager.Update();
        ASSERT_FALSE(Cached("budget/a.jobprobe"));

        const AsyncHandle<ProbeResource> again = _manager.Request<ProbeResource>("budget/a.jobprobe");
        EXPECT_TRUE(again.IsLoading());
        ASSERT_TRUE(Drain());
        EXPECT_TRUE(again.IsReady());
        EXPECT_TRUE(Cached("budget/a.jobprobe"));
        EXPECT_FALSE(Cached("budget/b.jobprobe")) << "a delivery is weighed like a blocking load";
    }

    TEST_F(ResourceBudgetTest, ADropByHandWaitsForTheGpuOnlyWhenItDestroysAResource) {
        Use("budget/evicted.jobprobe");
        const ResourceHandle<ProbeResource> held = _manager.Load<ProbeResource>("budget/held.jobprobe");

        EXPECT_TRUE(_manager.Evict("budget/held.jobprobe"));
        EXPECT_EQ(_renderer->waitIdleCalls, 0u);
        EXPECT_TRUE(_manager.Evict("budget/evicted.jobprobe"));
        EXPECT_EQ(_deaths.at, (Vector<uint32_t>{1}));

        Use("budget/replaced.jobprobe");
        _manager.Replace("budget/replaced.jobprobe"_intern, New<ProbeResource>("budget/replaced.jobprobe"_intern, ResourceState::Loaded, 1, &_deaths));
        EXPECT_EQ(_deaths.at, (Vector<uint32_t>{1, 2}));

        EXPECT_EQ(_manager.TrimCache(), 1u);
        EXPECT_EQ(_deaths.at, (Vector<uint32_t>{1, 2, 3}));
        EXPECT_EQ(_manager.TrimCache(), 0u);

        Use("budget/cleared.jobprobe");
        _manager.ClearCache();
        EXPECT_EQ(_deaths.at, (Vector<uint32_t>{1, 2, 3, 4}));
        EXPECT_EQ(_renderer->waitIdleCalls, 4u) << "a trim that frees nothing does not wait";
    }

    TEST_F(ResourceBudgetTest, TheBudgetIsReadFromTheApplicationConfig) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(R"(<root><assets budgetMB="256"/></root>)"));

        const ApplicationConfigLoad load = LoadApplicationConfig(deserializer);

        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(load.config._assets._budgetMB, 256u);
    }

}  // namespace BECore::Tests
