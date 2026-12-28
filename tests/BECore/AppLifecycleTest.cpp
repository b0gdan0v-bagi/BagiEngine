#include <BECore/Audio/AudioManager.h>
#include <BECore/FakeAudioBackend.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Lifecycle/LifecycleEvents.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/XmlResource.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Events/ApplicationEvents.h>
#include <Events/InputEvents.h>
#include <Events/SubscriptionHolder.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        struct LifecycleListener : public SubscriptionHolder {
            int background = 0;
            int foreground = 0;
            int lowMemory = 0;
            int quits = 0;
            bool audioSuspendedAtBackground = true;

            LifecycleListener() {
                Subscribe<LifecycleEvents::EnterBackgroundEvent, &LifecycleListener::OnBackground>(this);
                Subscribe<LifecycleEvents::EnterForegroundEvent, &LifecycleListener::OnForeground>(this);
                Subscribe<LifecycleEvents::LowMemoryEvent, &LifecycleListener::OnLowMemory>(this);
                Subscribe<ApplicationEvents::QuitEvent, &LifecycleListener::OnQuit>(this);
            }

            void OnBackground() {
                ++background;
                audioSuspendedAtBackground = CoreManager::GetAudio().IsSuspended();
            }
            void OnForeground() {
                ++foreground;
            }
            void OnLowMemory() {
                ++lowMemory;
            }
            void OnQuit() {
                ++quits;
            }
        };

        /// A subscriber of BackEvent that takes the press when `takes`; `took` is what TakeBack() answered it
        struct BackSubscriber : public SubscriptionHolder {
            BackSubscriber() {
                Subscribe<InputEvents::BackEvent, &BackSubscriber::OnBackEvent>(this);
            }

            void OnBackEvent(const InputEvents::BackEvent& /*event*/) {
                ++heard;
                if (takes) {
                    took = CoreManager::GetLifecycle().TakeBack();
                }
            }

            bool takes = false;
            bool took = false;
            int heard = 0;
        };

        /// Answers Back as `takes` says, like a canvas with or without an open window
        class BackHandlingUI : public IUIInputHandler {
        public:
            BackHandlingUI() {
                CoreManager::GetUIInput().Register(*this, 0);
            }
            ~BackHandlingUI() override {
                CoreManager::GetUIInput().Unregister(*this);
            }

            BackHandlingUI(const BackHandlingUI&) = delete;
            BackHandlingUI& operator=(const BackHandlingUI&) = delete;

            bool OnBack() override {
                return takes;
            }

            bool takes = true;
        };

    }  // namespace

    class AppLifecycleTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            AudioSettings settings;
            settings._voices = 2;
            CoreManager::GetAudio().Initialize(settings);
            backend = New<FakeAudioBackend>();
            CoreManager::GetAudio().SetBackend(backend);
        }

        void TearDown() override {
            CoreManager::GetLifecycle().Reset();
            CoreManager::GetAudio().SetSuspended(false);
            CoreManager::GetAudio().Shutdown();
            CoreManager::GetTime().Reset();
        }

        AppLifecycle& lifecycle = CoreManager::GetLifecycle();
        IntrusivePtr<FakeAudioBackend> backend;
    };

    TEST_F(AppLifecycleTest, BackgroundAndForegroundComeOnceEachAndTheSoundStopsBetween) {
        LifecycleListener listener;
        lifecycle.EnterBackground();
        lifecycle.EnterBackground();  // SDL sends Will and Did: one stay
        EXPECT_TRUE(lifecycle.IsInBackground());
        EXPECT_EQ(listener.background, 1);
        EXPECT_FALSE(listener.audioSuspendedAtBackground) << "the game saves while the sound still runs";
        EXPECT_TRUE(CoreManager::GetAudio().IsSuspended());

        lifecycle.EnterForeground();
        lifecycle.EnterForeground();
        EXPECT_FALSE(lifecycle.IsInBackground());
        EXPECT_EQ(listener.foreground, 1);
        EXPECT_FALSE(CoreManager::GetAudio().IsSuspended());
        EXPECT_EQ(backend->suspensions, (Vector<bool>{true, false}));
    }

    TEST_F(AppLifecycleTest, ForegroundWithoutBackgroundDoesNothing) {
        LifecycleListener listener;
        lifecycle.EnterForeground();
        EXPECT_EQ(listener.foreground, 0);
        EXPECT_TRUE(backend->suspensions.empty());
    }

    TEST_F(AppLifecycleTest, TheTimeAwayIsNoFrame) {
        Time& time = CoreManager::GetTime();
        const Time::Clock::time_point start{};
        time.TickAt(start);
        time.TickAt(start + std::chrono::milliseconds(16));
        const double before = time.GetTotalTime();

        lifecycle.EnterBackground();
        const Time::Clock::time_point back = start + std::chrono::minutes(5);
        lifecycle.EnterForeground(back);
        time.TickAt(back + std::chrono::milliseconds(16));
        EXPECT_NEAR(time.GetDeltaTime(), 0.016, 1e-6) << "the first frame after the return measures one frame, not Time::kMaxFrameTime";
        EXPECT_NEAR(time.GetTotalTime() - before, 0.016, 1e-6);
    }

    TEST_F(AppLifecycleTest, ASuspendedManagerStartsANewBackendSuspended) {
        lifecycle.EnterBackground();
        auto next = New<FakeAudioBackend>();
        CoreManager::GetAudio().SetBackend(next);
        EXPECT_EQ(next->suspensions, (Vector<bool>{true}));
    }

    TEST_F(AppLifecycleTest, BackAsksTheNewestHandlerFirst) {
        LifecycleListener listener;
        Vector<int> asked;
        lifecycle.AddBackHandler([&asked] {
            asked.push_back(1);
            return true;
        });
        const uint32_t top = lifecycle.AddBackHandler([&asked] {
            asked.push_back(2);
            return false;
        });
        EXPECT_TRUE(lifecycle.HandleBack());
        EXPECT_EQ(asked, (Vector<int>{2, 1}));
        EXPECT_EQ(listener.quits, 0);

        lifecycle.RemoveBackHandler(top);
        EXPECT_EQ(lifecycle.GetBackHandlerCount(), 1u);
    }

    TEST_F(AppLifecycleTest, BackThatNobodyTakesQuits) {
        LifecycleListener listener;
        EXPECT_FALSE(lifecycle.HandleBack());
        lifecycle.AddBackHandler([] { return false; });
        EXPECT_FALSE(lifecycle.HandleBack());
        EXPECT_EQ(listener.quits, 2);
    }

    TEST_F(AppLifecycleTest, AHandlerMayRemoveItselfAndPressBackAgain) {
        LifecycleListener listener;
        uint32_t id = 0;
        bool nested = true;
        id = lifecycle.AddBackHandler([&] {
            nested = lifecycle.HandleBack();
            lifecycle.RemoveBackHandler(id);
            return true;
        });
        EXPECT_TRUE(lifecycle.HandleBack());
        EXPECT_FALSE(nested);
        EXPECT_EQ(listener.quits, 0) << "the press inside a handler does not quit";
        EXPECT_EQ(lifecycle.GetBackHandlerCount(), 0u);
    }

    TEST_F(AppLifecycleTest, AHandlerThatAddsHandlersKeepsItsCapturesAndStays) {
        AppLifecycle& lifecycle = CoreManager::GetLifecycle();
        constexpr int32_t kAdded = 8;  ///< enough for the list to move more than once
        String seen;
        lifecycle.AddBackHandler([&seen, name = String("screen")] {
            for (int32_t i = 0; i < kAdded; ++i) {
                CoreManager::GetLifecycle().AddBackHandler([] { return false; });
            }
            seen = name;
            return true;
        });

        EXPECT_TRUE(lifecycle.OfferBack());
        EXPECT_EQ(seen, "screen");
        EXPECT_EQ(lifecycle.GetBackHandlerCount(), static_cast<size_t>(kAdded) + 1);
        seen.clear();
        EXPECT_TRUE(lifecycle.OfferBack()) << "the handler went back into its entry";
        EXPECT_EQ(seen, "screen");
    }

    TEST_F(AppLifecycleTest, LowMemoryDropsTheResourcesNoHandleHolds) {
        LifecycleListener listener;
        ResourceManager& resources = CoreManager::GetResourceManager();
        resources.ClearCache();
        {
            const ResourceHandle<XmlResource> dropped = resources.Load<XmlResource>("config/ApplicationConfig.xml");
            ASSERT_TRUE(dropped);
        }
        const String keptPath = "config/LoggerConfig.xml";
        const ResourceHandle<XmlResource> kept = resources.Load<XmlResource>(keptPath);
        ASSERT_TRUE(kept);
        ASSERT_EQ(resources.GetCache().GetCount(), 2u);

        lifecycle.OnLowMemory();
        EXPECT_EQ(listener.lowMemory, 1);
        EXPECT_EQ(resources.GetCache().GetCount(), 1u);
        EXPECT_TRUE(resources.GetCache().Holds(PoolString::Intern(keptPath), kept.Get()));
        resources.ClearCache();
    }

    TEST_F(AppLifecycleTest, TheUIHasBackBeforeTheHandlersAndOfferingItNeverQuits) {
        BackHandlingUI ui;
        LifecycleListener listener;
        int asked = 0;
        lifecycle.AddBackHandler([&asked] {
            ++asked;
            return false;
        });

        EXPECT_TRUE(lifecycle.HandleBack());
        EXPECT_EQ(asked, 0);

        ui.takes = false;
        EXPECT_FALSE(lifecycle.OfferBack());
        EXPECT_EQ(asked, 1);
        EXPECT_EQ(listener.quits, 0);

        EXPECT_FALSE(lifecycle.HandleBack());
        EXPECT_EQ(listener.quits, 1);
    }

    TEST_F(AppLifecycleTest, ALeaveGuardHoldsAQuitItTakesUntilItIsRemoved) {
        LifecycleListener listener;
        bool takes = true;
        Vector<LeaveKind> asked;
        const uint32_t guard = lifecycle.SetLeaveGuard([&takes, &asked](LeaveKind kind) {
            asked.push_back(kind);
            return takes;
        });

        lifecycle.RequestQuit();
        EXPECT_TRUE(lifecycle.OfferLeave(LeaveKind::ModeSwitch));
        EXPECT_EQ(listener.quits, 0);
        EXPECT_EQ(asked, (Vector<LeaveKind>{LeaveKind::Quit, LeaveKind::ModeSwitch}));

        takes = false;
        lifecycle.RequestQuit();
        EXPECT_FALSE(lifecycle.OfferLeave(LeaveKind::ModeSwitch));
        EXPECT_EQ(listener.quits, 1);

        takes = true;
        lifecycle.RemoveLeaveGuard(guard);
        lifecycle.RequestQuit();
        EXPECT_FALSE(lifecycle.OfferLeave(LeaveKind::ModeSwitch));
        EXPECT_EQ(listener.quits, 2);
        EXPECT_EQ(asked.size(), 4u);
    }

    TEST_F(AppLifecycleTest, AnOwnerRemovesOnlyItsOwnLeaveGuard) {
        const uint32_t first = lifecycle.SetLeaveGuard([](LeaveKind) { return false; });
        lifecycle.SetLeaveGuard([](LeaveKind) { return true; });

        lifecycle.RemoveLeaveGuard(first);

        EXPECT_TRUE(lifecycle.OfferLeave(LeaveKind::Quit)) << "the newer owner's guard went with the older one's removal";
    }

    TEST_F(AppLifecycleTest, BackEventComesAfterTheHandlersAndBeforeTheGuards) {
        LifecycleListener listener;
        BackSubscriber subscriber;
        bool handlerTakes = true;
        int guarded = 0;
        lifecycle.AddBackHandler([&handlerTakes] { return handlerTakes; });
        lifecycle.AddBackGuard([&guarded] {
            ++guarded;
            return false;
        });

        EXPECT_TRUE(lifecycle.HandleBack());
        EXPECT_EQ(subscriber.heard, 0);

        handlerTakes = false;
        EXPECT_FALSE(lifecycle.HandleBack());
        EXPECT_EQ(subscriber.heard, 1);
        EXPECT_EQ(guarded, 1);
        EXPECT_EQ(listener.quits, 1);

        subscriber.takes = true;
        EXPECT_TRUE(lifecycle.HandleBack());
        EXPECT_EQ(guarded, 1);
        EXPECT_EQ(listener.quits, 1);
    }

    TEST_F(AppLifecycleTest, OnlyOneCallOfADeliveryOfBackEventTakesThePress) {
        BackSubscriber first;
        BackSubscriber second;
        first.takes = true;
        second.takes = true;
        bool takenByHandler = true;
        lifecycle.AddBackHandler([this, &takenByHandler] {
            takenByHandler = lifecycle.TakeBack();
            return false;
        });
        EXPECT_FALSE(lifecycle.TakeBack());

        EXPECT_TRUE(lifecycle.OfferBack());

        EXPECT_FALSE(takenByHandler);
        EXPECT_NE(first.took, second.took);
        EXPECT_FALSE(lifecycle.TakeBack());
    }

}  // namespace BECore::Tests
