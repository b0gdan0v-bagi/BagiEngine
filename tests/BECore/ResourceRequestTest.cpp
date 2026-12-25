#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/XmlResourceLoader.h>
#include <Common/AssetProbe.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/Wait.h>
#include <thread>

namespace BECore::Tests {

    /// A manager of its own with probe loaders: nothing of it outlives a case
    class ResourceRequestTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
#if BE_SINGLE_THREAD
            GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
            _manager.RegisterLoader(_jobs);
            _manager.RegisterLoader(_plain);
            _manager.RegisterLoader(New<XmlResourceLoader>());
        }

        // The pool tasks of a case refer to its loaders, so none may be left behind
        void TearDown() override {
            EXPECT_TRUE(Drain());
        }

        [[nodiscard]] AsyncHandle<ProbeResource> Request(StringView path) {
            return _manager.Request<ProbeResource>(path);
        }

        [[nodiscard]] bool Drain() {
            return WaitUntil([this] {
                _manager.Update();
                return _manager.GetPendingCount() == 0;
            });
        }

        [[nodiscard]] bool WaitDecoded(size_t count) {
            return WaitUntil([this, count] { return _manager.GetDecodedCount() >= count; });
        }

        IntrusivePtr<JobProbeLoader> _jobs = New<JobProbeLoader>();
        IntrusivePtr<PlainProbeLoader> _plain = New<PlainProbeLoader>();
        ResourceManager _manager;
    };

    TEST_F(ResourceRequestTest, DecodesOffTheMainThreadAndIsDeliveredByUpdate) {
        const AsyncHandle<ProbeResource> handle = Request("request/a.jobprobe");
        ASSERT_TRUE(WaitDecoded(1));

        EXPECT_EQ(_jobs->offMainDecodes, 1u);
        EXPECT_TRUE(handle.IsLoading()) << "a decoded load is not delivered until Update";
        EXPECT_EQ(handle.Get(), nullptr);
        EXPECT_EQ(_jobs->finishes, 0u);

        _manager.Update();

        ASSERT_TRUE(handle.IsReady());
        EXPECT_EQ(handle.Get()->GetPath(), "request/a.jobprobe"_intern);
        EXPECT_EQ(_manager.GetPendingCount(), 0u);
        EXPECT_EQ(_manager.Load<ProbeResource>("request/a.jobprobe").Get(), handle.Get()) << "the delivery fills the cache";
        EXPECT_TRUE(Request("request/a.jobprobe").IsReady()) << "a cached resource is ready at once";
    }

    TEST_F(ResourceRequestTest, AFailureReadsAsFailedAndIsLoggedOnce) {
        LogRecorder log;

        const AsyncHandle<ProbeResource> unknown = Request("request/a.nosuchtype");
        EXPECT_TRUE(unknown.IsFailed()) << "no loader: there is nothing to wait for";

        const AsyncHandle<XmlResource> missing = _manager.Request<XmlResource>("request/missing.xml");
        const AsyncHandle<ProbeResource> null = Request("request/null.plainprobe");
        const AsyncHandle<ProbeResource> broken = Request("request/broken.plainprobe");
        ASSERT_TRUE(Drain());

        EXPECT_TRUE(missing.IsFailed());
        EXPECT_EQ(missing.Get(), nullptr);
        EXPECT_TRUE(null.IsFailed());
        EXPECT_TRUE(broken.IsFailed());
        EXPECT_TRUE(_manager.Request<XmlResource>("request/missing.xml").IsFailed());
        ASSERT_TRUE(Drain());

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"request/a.nosuchtype"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Failed to load resource: request/missing.xml"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"request/null.plainprobe"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"request/broken.plainprobe"}), 1u);
    }

    TEST_F(ResourceRequestTest, RequestsOfAPendingPathAreOneLoad) {
        const AsyncHandle<ProbeResource> first = Request("request/a.jobprobe");
        const AsyncHandle<ProbeResource> second = Request("request/a.jobprobe");
        EXPECT_EQ(_manager.GetPendingCount(), 1u);
        ASSERT_TRUE(Drain());

        EXPECT_EQ(_jobs->GetDecoded().size(), 1u);
        ASSERT_TRUE(first.IsReady());
        EXPECT_EQ(second.Get(), first.Get());
    }

    TEST_F(ResourceRequestTest, OnlyAFewLoadsRunAtOnceAndTheRestWaitInOrder) {
        constexpr size_t kBound = ResourceLoadQueue::kMaxInFlight;
        Vector<AsyncHandle<ProbeResource>> handles;
        for (size_t i = 0; i < 2 * kBound; ++i) {
            handles.push_back(Request(Format("request/{}.jobprobe", i)));
        }
        ASSERT_TRUE(WaitDecoded(kBound));
        std::this_thread::sleep_for(std::chrono::milliseconds(20));

        const Vector<PoolString> decoded = _jobs->GetDecoded();
        ASSERT_EQ(decoded.size(), kBound) << "a decoded load holds its slot until it is delivered";
        for (size_t i = 0; i < kBound; ++i) {
            EXPECT_NE(eastl::find(decoded.begin(), decoded.end(), PoolString::Intern(Format("request/{}.jobprobe", i))), decoded.end()) << i;
        }

        _manager.Update();
        for (size_t i = 0; i < handles.size(); ++i) {
            EXPECT_EQ(handles[i].IsReady(), i < kBound) << i;
        }
        ASSERT_TRUE(Drain());
        for (const AsyncHandle<ProbeResource>& handle : handles) {
            EXPECT_TRUE(handle.IsReady());
        }
    }

    TEST_F(ResourceRequestTest, AFrameUploadsUpToItsBudgetAndOneLoadAtLeast) {
        AssetSettings settings;
        settings._uploadKBPerFrame = 2;
        _manager.SetSettings(settings);
        _jobs->uploadBytes = 1024;
        for (size_t i = 0; i < 3; ++i) {
            static_cast<void>(Request(Format("request/{}.jobprobe", i)));
        }
        ASSERT_TRUE(WaitDecoded(3));
        _manager.Update();
        EXPECT_EQ(_jobs->finishes, 2u);
        _manager.Update();
        EXPECT_EQ(_jobs->finishes, 3u);

        _jobs->uploadBytes = 10 * 1024;
        static_cast<void>(Request("request/big.jobprobe"));
        static_cast<void>(Request("request/bigger.jobprobe"));
        ASSERT_TRUE(WaitDecoded(2));
        _manager.Update();
        EXPECT_EQ(_jobs->finishes, 4u);
    }

    TEST_F(ResourceRequestTest, ALoadEvictedWhilePendingStaysOutOfTheCache) {
        const AsyncHandle<ProbeResource> evicted = Request("request/evicted.jobprobe");
        ASSERT_TRUE(WaitDecoded(1));
        _manager.Evict("request/evicted.jobprobe");

        const AsyncHandle<ProbeResource> again = Request("request/evicted.jobprobe");
        ASSERT_TRUE(Drain());
        ASSERT_TRUE(evicted.IsReady());
        ASSERT_TRUE(again.IsReady());
        EXPECT_NE(again.Get(), evicted.Get()) << "a request after the evict reads the file again";
        EXPECT_TRUE(_manager.GetCache().Holds("request/evicted.jobprobe"_intern, again.Get()));

        const AsyncHandle<ProbeResource> cleared = Request("request/cleared.jobprobe");
        _manager.ClearCache();
        ASSERT_TRUE(Drain());
        EXPECT_TRUE(cleared.IsReady());
        EXPECT_EQ(_manager.GetCache().GetCount(), 0u);
    }

    TEST_F(ResourceRequestTest, ALoadOfAPendingPathDoesNotWaitAndItsObjectIsKept) {
        const AsyncHandle<ProbeResource> handle = Request("request/a.jobprobe");
        ASSERT_TRUE(WaitDecoded(1));

        const ResourceHandle<ProbeResource> loaded = _manager.Load<ProbeResource>("request/a.jobprobe");
        ASSERT_TRUE(loaded);
        ASSERT_TRUE(Drain());

        EXPECT_EQ(handle.Get(), loaded.Get());
        EXPECT_EQ(_jobs->finishes, 0u) << "no second upload";
    }

    TEST_F(ResourceRequestTest, ALoaderThatDidNotOptInLoadsOnTheMainThreadOnePerFrame) {
        const AsyncHandle<ProbeResource> first = Request("request/a.plainprobe");
        const AsyncHandle<ProbeResource> second = Request("request/b.plainprobe");
        ASSERT_TRUE(WaitDecoded(2));
        EXPECT_EQ(_plain->loads, 0u);

        _manager.Update();
        EXPECT_EQ(_plain->loads, 1u);
        _manager.Update();
        EXPECT_EQ(_plain->loads, 2u);
        EXPECT_EQ(_plain->offMainLoads, 0u);
        EXPECT_TRUE(first.IsReady());
        EXPECT_TRUE(second.IsReady());
    }

    TEST_F(ResourceRequestTest, ALoaderThatOptedInLoadsOnThePool) {
        ResourceManager manager;
        const IntrusivePtr<PlainProbeLoader> loader = New<PlainProbeLoader>(true);
        manager.RegisterLoader(loader);

        const AsyncHandle<ProbeResource> handle = manager.Request<ProbeResource>("request/a.plainprobe");
        ASSERT_TRUE(WaitUntil([&manager] {
            manager.Update();
            return manager.GetPendingCount() == 0;
        }));

        EXPECT_TRUE(handle.IsReady());
        EXPECT_EQ(loader->loads, 1u);
        EXPECT_EQ(loader->offMainLoads, 1u);
    }

    TEST_F(ResourceRequestTest, TheAssetSettingsAreReadFromTheApplicationConfig) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(R"(<root><assets budgetMB="256" uploadKBPerFrame="16"><placeholder r="1" g="2" b="3" a="4"/></assets></root>)"));

        const ApplicationConfigLoad load = LoadApplicationConfig(deserializer);

        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(load.config._assets._budgetMB, 256u);
        EXPECT_EQ(load.config._assets._uploadKBPerFrame, 16u);
        EXPECT_TRUE(ColorsEqual(load.config._assets._placeholder, Color{1, 2, 3, 4}));
    }

}  // namespace BECore::Tests
