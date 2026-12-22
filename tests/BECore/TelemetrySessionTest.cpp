#include <BECore/Audio/AudioManager.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Lifecycle/LifecycleEvents.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Telemetry/TelemetryFrameTimes.h>
#include <BECore/TelemetryTestSupport.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <SDL3/SDL_platform.h>
#include <gtest/gtest.h>

namespace BECore::Tests {
    namespace {

        using std::chrono::milliseconds;
        using std::chrono::seconds;

        FrameStats Frame(double cpuMs, bool paused = false) {
            FrameStats stats;
            stats.cpuMs = cpuMs;
            stats.paused = paused;
            return stats;
        }

        /// The `data` of each sealed event named @p event, in the order of recording; the views point into @p tapes and the channel's pieces
        Vector<JsonView> EventData(const Telemetry& telemetry, StringView event, Vector<UniquePtr<JsonTape>>& tapes) {
            Vector<JsonView> found;
            for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
                StringView bytes(piece.bytes);
                while (!bytes.empty()) {
                    const size_t end = bytes.find('\n');
                    const StringView line = bytes.substr(0, end);
                    bytes.remove_prefix(end == StringView::npos ? bytes.size() : end + 1);
                    UniquePtr<JsonTape> tape = MakeUnique<JsonTape>();
                    EXPECT_TRUE(tape->Parse(line).has_value());
                    const JsonView json(*tape, 0);
                    const auto name = json.Find("event");
                    if (name && name->TextEquals(event)) {
                        found.push_back(*json.Find("data"));
                        tapes.push_back(std::move(tape));
                    }
                }
            }
            return found;
        }

        double NumberOf(const JsonView& data, StringView key) {
            const auto member = data.Find(key);
            EXPECT_TRUE(member.has_value()) << "no member " << String(key).c_str();
            return member ? member->AsDouble().value_or(-1.0) : -1.0;
        }

        String TextOf(const JsonView& data, StringView key) {
            const auto member = data.Find(key);
            EXPECT_TRUE(member.has_value()) << "no member " << String(key).c_str();
            return member ? String(member->Text().value_or("")) : String();
        }

        const TelemetryEnvironment kEnvironment{.windowWidth = 640, .windowHeight = 360, .pixelDensity = 2.0f, .displayScale = 1.5f, .language = "en"_intern};

        /// An open channel on a fake clock that nothing but the test feeds
        class TelemetrySessionTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _telemetry.Open(MakeTelemetryOptions(_clock));
            }

            size_t Count(StringView event) {
                return EventData(_telemetry, event, _tapes).size();
            }

            TelemetryTestClock _clock;
            Telemetry _telemetry;
            Vector<UniquePtr<JsonTape>> _tapes;
        };

        /// A game that records something when the app leaves the screen
        struct BackgroundSender : public SubscriptionHolder {
            BackgroundSender() {
                Subscribe<LifecycleEvents::EnterBackgroundEvent, &BackgroundSender::OnBackground>(this);
            }

            void OnBackground() {
                CoreManager::GetTelemetry().Send(TelemetryTestLevel{.level = 7});
            }
        };

        class TelemetryEngineTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void TearDown() override {
                CoreManager::GetTelemetry().Close();
                CoreManager::GetLifecycle().Reset();
                CoreManager::GetAudio().SetSuspended(false);
                CoreManager::GetTime().Reset();
            }

            TelemetryOptions Options() const {
                return {.directory = _save, .app = "TestApp", .appVersion = "1.2.3"};
            }

            TestTempFolder _folder{"telemetry_engine"};
            Path _save{_folder.PathOf("save")};
        };

    }  // namespace

    TEST_F(TelemetryEngineTest, ABackgroundStoresWhatItsHandlersSent) {
        Telemetry& telemetry = CoreManager::GetTelemetry();
        telemetry.Open(Options());
        telemetry.SetConsent(TelemetryConsent::Granted);
        const BackgroundSender sender;

        CoreManager::GetLifecycle().EnterBackground();

        // What a next run finds on the disk: a process in the background may end without a word
        Telemetry next;
        next.Open(Options());
        ASSERT_EQ(next.GetSealedPieces().size(), 1u);
        EXPECT_NE(StringView(next.GetSealedPieces()[0].bytes).find(R"("level":7)"), StringView::npos);
    }

    TEST(TelemetryFrameTimesTest, PercentilesAndTheWorstFramesOfTheRun) {
        TelemetryFrameTimes times;
        EXPECT_EQ(times.GetPercentileMs(50), 0.0f);
        constexpr int kFrames = 100;
        for (int i = 1; i <= kFrames; ++i) {
            FrameStats stats = Frame(i);
            stats.stageMs[+FrameStage::Present] = i * 0.25;
            times.Add(stats, i);
        }
        times.Add(Frame(1000.0, /*paused=*/true), 500.0);

        EXPECT_EQ(times.GetCount(), 100u);
        // Rounded up to the bucket's width
        EXPECT_EQ(times.GetPercentileMs(50), 50.5f);
        EXPECT_EQ(times.GetPercentileMs(95), 95.5f);
        EXPECT_EQ(times.GetPercentileMs(100), 100.0f) << "never over the worst frame";
        const auto worst = times.GetWorst();
        ASSERT_EQ(worst.size(), TelemetryFrameTimes::kWorstFrames);
        for (size_t i = 0; i < worst.size(); ++i) {
            const int frame = kFrames - static_cast<int>(i);
            EXPECT_EQ(worst[i].cpuMs, static_cast<float>(frame));
            EXPECT_EQ(worst[i].t, frame);
            EXPECT_EQ(worst[i].presentMs, frame * 0.25f);
        }
    }

    TEST(TelemetryFrameTimesTest, AFrameBeyondTheBucketsIsStillTheWorst) {
        TelemetryFrameTimes times;
        constexpr double kLong = TelemetryFrameTimes::kBucketMs * TelemetryFrameTimes::kBucketCount * 4;
        times.Add(Frame(kLong), 1.0);
        EXPECT_EQ(times.GetPercentileMs(50), static_cast<float>(kLong));
    }

    TEST_F(TelemetrySessionTest, TheStartTheLoadAndTheSummaryReachTheReceiver) {
        _telemetry.SetConsent(TelemetryConsent::Granted);
        FakeTelemetryTransport& fake = SetFakeTransport(_telemetry);
        _telemetry.RecordLoaded(kEnvironment, 1.25);
        _clock.Advance(seconds(2));
        _telemetry.AddFrame(Frame(10.0), "ru"_intern);
        _telemetry.EnterBackground();

        const Vector<JsonView> started = EventData(_telemetry, "TelemetrySessionStarted", _tapes);
        ASSERT_EQ(started.size(), 1u);
        EXPECT_EQ(TextOf(started[0], "platform"), SDL_GetPlatform());
        EXPECT_EQ(NumberOf(started[0], "windowWidth"), 640.0);
        EXPECT_EQ(NumberOf(started[0], "windowHeight"), 360.0);
        EXPECT_EQ(NumberOf(started[0], "pixelDensity"), 2.0);
        EXPECT_EQ(NumberOf(started[0], "displayScale"), 1.5);
        EXPECT_EQ(TextOf(started[0], "language"), "en");
        const Vector<JsonView> loaded = EventData(_telemetry, "TelemetrySessionLoaded", _tapes);
        ASSERT_EQ(loaded.size(), 1u);
        EXPECT_EQ(NumberOf(loaded[0], "seconds"), 1.25);
        const Vector<JsonView> summary = EventData(_telemetry, "TelemetrySessionSummary", _tapes);
        ASSERT_EQ(summary.size(), 1u);
        EXPECT_EQ(NumberOf(summary[0], "frames"), 1.0);
        EXPECT_EQ(NumberOf(summary[0], "p50Ms"), 10.0);
        EXPECT_EQ(TextOf(summary[0], "language"), "ru") << "the language of now, not the one of the start";
        const auto worst = summary[0].Find("worst");
        ASSERT_TRUE(worst.has_value());
        size_t worstCount = 0;
        for (const JsonView frame : worst->Items()) {
            EXPECT_EQ(NumberOf(frame, "cpuMs"), 10.0);
            ++worstCount;
        }
        EXPECT_EQ(worstCount, 1u);

        _telemetry.Update(_clock.now);
        _telemetry.Update(_clock.now);
        ASSERT_EQ(fake.delivered.size(), 1u);
        EXPECT_NE(StringView(fake.delivered[0].bytes).find("TelemetrySessionSummary"), StringView::npos);
    }

    TEST_F(TelemetrySessionTest, AGrantAfterTheFirstFrameRecordsTheStartOnce) {
        _telemetry.RecordLoaded(kEnvironment, 1.25);
        _telemetry.Flush();
        EXPECT_TRUE(_telemetry.GetSealedPieces().empty());

        _telemetry.SetConsent(TelemetryConsent::Granted);
        _telemetry.SetConsent(TelemetryConsent::Granted);
        _telemetry.Flush();
        EXPECT_EQ(Count("TelemetrySessionStarted"), 1u);
        EXPECT_EQ(Count("TelemetrySessionLoaded"), 1u);
    }

    TEST_F(TelemetrySessionTest, TheTimeInTheBackgroundIsNoPartOfTheSession) {
        _telemetry.SetConsent(TelemetryConsent::Granted);
        _clock.Advance(seconds(10));
        _telemetry.AddFrame(Frame(10.0), "en"_intern);
        _telemetry.EnterBackground();
        _clock.Advance(seconds(100));
        _telemetry.EnterForeground();
        _clock.Advance(seconds(5));
        _telemetry.EnterBackground();

        const Vector<JsonView> summary = EventData(_telemetry, "TelemetrySessionSummary", _tapes);
        ASSERT_EQ(summary.size(), 2u);
        EXPECT_EQ(NumberOf(summary[0], "foregroundSeconds"), 10.0);
        EXPECT_EQ(NumberOf(summary[1], "foregroundSeconds"), 15.0);
    }

    TEST_F(TelemetrySessionTest, ASecondBackgroundDoesNotMoveTheStartOfTheTimeAway) {
        _telemetry.SetConsent(TelemetryConsent::Granted);
        _clock.Advance(seconds(10));
        _telemetry.AddFrame(Frame(10.0), "en"_intern);
        _telemetry.EnterBackground();
        _clock.Advance(seconds(100));
        _telemetry.EnterBackground();
        _telemetry.EnterForeground();
        _clock.Advance(seconds(5));
        _telemetry.EnterBackground();

        const Vector<JsonView> summary = EventData(_telemetry, "TelemetrySessionSummary", _tapes);
        ASSERT_FALSE(summary.empty());
        EXPECT_EQ(NumberOf(summary.back(), "foregroundSeconds"), 15.0);
    }

    TEST_F(TelemetrySessionTest, AFedFrameAllocatesNothing) {
        _telemetry.SetConsent(TelemetryConsent::Granted);
        const PoolString language = "en"_intern;
        FrameStats stats = Frame(1.0);
        ExpectNoAllocations([&] {
            for (int i = 0; i < 100; ++i) {
                stats.cpuMs = i;
                _telemetry.AddFrame(stats, language);
            }
        });
    }

}  // namespace BECore::Tests
