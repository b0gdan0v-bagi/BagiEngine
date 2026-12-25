#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/XmlResourceLoader.h>
#include <Common/AssetProbe.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Wait.h>

namespace BECore::Tests {

    /// A manager of its own with probe loaders, and a renderer that counts the waits for the GPU
    class AssetGroupTest : public ::testing::Test {
    protected:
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
            _manager.RegisterLoader(_jobs);
            _manager.RegisterLoader(New<XmlResourceLoader>());
        }

        // The pool tasks of a case refer to its loaders, so none may be left behind
        void TearDown() override {
            EXPECT_TRUE(Drain());
            CoreManager::GetRendererManager().SetRenderer({});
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

    TEST_F(AssetGroupTest, ProgressGoesToOneAlsoWithAMissingFile) {
        LogRecorder log;
        _jobs->resourceBytes = 100;
        AssetGroup& group = _manager.GetGroup("level"_intern);
        EXPECT_EQ(group.GetProgress(), 1.0f) << "an empty group has nothing to wait for";
        EXPECT_TRUE(group.IsDone());

        const Array<PoolString, 2> paths{"group/a.jobprobe"_intern, "group/b.jobprobe"_intern};
        group.Add(paths);
        group.Add("group/missing.xml");
        group.Add("group/a.jobprobe");

        EXPECT_EQ(&_manager.GetGroup("level"_intern), &group);
        EXPECT_EQ(group.GetTotalCount(), 3u);
        EXPECT_EQ(group.GetProgress(), 0.0f);
        EXPECT_FALSE(group.IsDone());
        ASSERT_TRUE(Drain());

        EXPECT_EQ(group.GetProgress(), 1.0f);
        EXPECT_TRUE(group.IsDone());
        EXPECT_EQ(group.GetLoadedCount(), 2u);
        EXPECT_EQ(group.GetFailedCount(), 1u);
        EXPECT_EQ(group.GetMemoryUsage(), 200u);
    }

    TEST_F(AssetGroupTest, AReleasedGroupIsFreedByTheNextUpdateAfterAWaitForTheGpu) {
        AssetGroup& group = _manager.GetGroup("level"_intern);
        group.Add("group/a.jobprobe");
        group.Add("group/b.jobprobe");
        ASSERT_TRUE(Drain());
        const ResourceHandle<ProbeResource> other = _manager.Load<ProbeResource>("group/outside.jobprobe");
        static_cast<void>(_manager.Load<ProbeResource>("group/idle.jobprobe"));
        _deaths.at.clear();

        _manager.ReleaseGroup("level"_intern);
        EXPECT_EQ(group.GetTotalCount(), 0u);
        EXPECT_TRUE(_deaths.at.empty()) << "nothing is freed in the middle of a frame";
        EXPECT_EQ(_renderer->waitIdleCalls, 0u);

        _manager.Update();

        EXPECT_EQ(_deaths.at, (Vector<uint32_t>{1, 1}));
        EXPECT_FALSE(Cached("group/a.jobprobe"));
        EXPECT_FALSE(Cached("group/b.jobprobe"));
        EXPECT_TRUE(Cached("group/outside.jobprobe"));
        EXPECT_TRUE(Cached("group/idle.jobprobe")) << "a release frees what the group listed, it does not trim the cache";

        _manager.Update();
        EXPECT_EQ(_renderer->waitIdleCalls, 1u);
    }

    TEST_F(AssetGroupTest, WhatTheReleasedResourcesHoldOfEachOtherIsFreedWithThem) {
        AssetGroup& group = _manager.GetGroup("level"_intern);
        group.Add("group/a.jobprobe");
        group.Add("group/b.jobprobe");
        group.Add("group/c.jobprobe");
        ASSERT_TRUE(Drain());
        Vector<PoolString> order;
        group.ForEachLoaded([&order](PoolString path, const IResource&) { order.push_back(path); });
        ASSERT_EQ(order.size(), 3u);
        // Each holds the one the release comes to before it, so no single pass in that order frees them
        for (size_t i = 1; i < order.size(); ++i) {
            const ResourceHandle<ProbeResource> holder = _manager.Load<ProbeResource>(order[i].ToStringView());
            ASSERT_TRUE(holder);
            holder->holds = _manager.Load<ProbeResource>(order[i - 1].ToStringView()).GetPtr();
        }

        _manager.ReleaseGroup("level"_intern);
        _manager.Update();

        for (const PoolString path : order) {
            EXPECT_FALSE(Cached(path.ToStringView())) << path.CStr();
        }
    }

    TEST_F(AssetGroupTest, WhatAnotherGroupOrAHandleHoldsStays) {
        AssetGroup& level = _manager.GetGroup("level"_intern);
        level.Add("group/shared.jobprobe");
        level.Add("group/held.jobprobe");
        level.Add("group/own.jobprobe");
        _manager.GetGroup("common"_intern).Add("group/shared.jobprobe");
        const AsyncHandle<ProbeResource> held = _manager.Request<ProbeResource>("group/held.jobprobe");
        ASSERT_TRUE(Drain());

        _manager.ReleaseGroup("level"_intern);
        _manager.ReleaseGroup("nosuchgroup"_intern);
        _manager.Update();

        EXPECT_TRUE(Cached("group/shared.jobprobe"));
        EXPECT_TRUE(Cached("group/held.jobprobe"));
        EXPECT_FALSE(Cached("group/own.jobprobe"));
        EXPECT_TRUE(held.IsReady());

        _manager.ReleaseGroup("common"_intern);
        _manager.Update();
        EXPECT_FALSE(Cached("group/shared.jobprobe"));
    }

    TEST_F(AssetGroupTest, AReleaseDuringALoadCancelsWhatNobodyElseAskedFor) {
        constexpr size_t kInFlight = ResourceLoadQueue::kMaxInFlight;
        AssetGroup& group = _manager.GetGroup("level"_intern);
        for (size_t i = 0; i < kInFlight + 2; ++i) {
            group.Add(Format("group/{}.jobprobe", i));
        }
        const AsyncHandle<ProbeResource> asked = _manager.Request<ProbeResource>(Format("group/{}.jobprobe", kInFlight + 1));

        _manager.ReleaseGroup("level"_intern);
        EXPECT_EQ(_manager.GetPendingCount(), kInFlight + 1) << "the queued load nobody else asked for is gone at once";
        ASSERT_TRUE(Drain());

        EXPECT_EQ(_jobs->finishes, 1u) << "what was already decoding is dropped, not uploaded";
        EXPECT_TRUE(asked.IsReady());
        EXPECT_EQ(_manager.GetCache().GetCount(), 1u);
    }

    TEST_F(AssetGroupTest, AReleasedPathAskedAgainBeforeItFinishesIsLoaded) {
        _manager.GetGroup("level"_intern).Add("group/a.jobprobe");
        _manager.ReleaseGroup("level"_intern);
        _manager.GetGroup("next"_intern).Add("group/a.jobprobe");
        ASSERT_TRUE(Drain());

        EXPECT_EQ(_manager.GetGroup("next"_intern).GetLoadedCount(), 1u);
        EXPECT_EQ(_jobs->GetDecoded().size(), 1u);
        EXPECT_TRUE(Cached("group/a.jobprobe"));
    }

}  // namespace BECore::Tests
