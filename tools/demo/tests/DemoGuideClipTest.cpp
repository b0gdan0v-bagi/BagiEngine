#include <BECore/Animation/Easing.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Clips/ClipEvents.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kBadge = "Badge";
        constexpr const char* kMark = "Mark";
        constexpr const char* kSparks = "Sparks";
        constexpr const char* kSoundPath = "assets/sounds/Blip.wav";

        // The example's numbers, as the page states them: a clip of two seconds that peaks at one
        constexpr float kPeak = 1.0f;
        constexpr float kSparksEnd = 1.75f;
        constexpr float kWobbleEnd = 1.5f;
        constexpr float kBadgeX = 560.0f;
        constexpr float kWobbleX = 584.0f;
        constexpr float kBiggest = 1.5f;
        constexpr float kSoundVolume = 0.8f;
        constexpr float kTolerance = 1e-3f;
        constexpr int kColorTolerance = 1;

        /// The frames that make @p seconds (the frame time is a power of two, so the sum is exact)
        constexpr int FramesOf(float seconds) {
            return static_cast<int>(seconds * 32.0f);
        }

        /// The guide page reads the example from the source tree, as the picture of the page does
        Path ExampleFolder() {
            return Path(BagiContentRoots::kEngine) / "docs" / "guide" / "examples" / "clips";
        }

        class PeakCounter : public SubscriptionHolder {
        public:
            PeakCounter() {
                Subscribe<AnimationEvents::ClipEvent, &PeakCounter::OnEvent>(this);
            }

            Vector<AnimationEvents::ClipEvent> heard;

        private:
            void OnEvent(const AnimationEvents::ClipEvent& event) {
                heard.push_back(event);
            }
        };

    }  // namespace

    class DemoGuideClipTest : public DemoSceneFixture {
    protected:
        static_assert(FramesOf(kPeak) == 32);

        void SetUp() override {
            // The clip is read by its name when the scene attaches, and its sound is loaded then, so both are in place before the scene loads
            _files.AddContentRoot(BagiContentRoots::kEngine);
            _files.AddContentRoot(ExampleFolder());
            _files.Initialize();
            _configs = MakeUnique<ConfigManager>(_files);
            _configs->Initialize();
            _gameConfigs = BECore::Tests::EngineEnvironment::UseConfigManager(std::move(_configs));
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, ExampleFolder() / "assets"));
            _requestsBefore = CoreManager::GetAudio().GetRequestCount();
            ASSERT_NO_FATAL_FAILURE(LoadScene(ExampleFolder() / "config" / "SceneConfig.xml"));
        }

        void TearDown() override {
            _peaks.heard.clear();
            DemoSceneFixture::TearDown();
            CoreManager::GetTweens().Clear();
            _configs = BECore::Tests::EngineEnvironment::UseConfigManager(std::move(_gameConfigs));
        }

        void Run(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
        }

        const TransformComponent& BadgeTransform() const {
            return BECore::Tests::Require(Node(kBadge).GetComponent<TransformComponent>());
        }

        const ParticleEmitterComponent& Emitter() const {
            return BECore::Tests::Require(Node(kSparks).GetComponent<ParticleEmitterComponent>());
        }

        uint64_t SoundsAskedFor() const {
            return CoreManager::GetAudio().GetRequestCount() - _requestsBefore;
        }

        FileSystem _files;
        UniquePtr<ConfigManager> _configs;
        UniquePtr<ConfigManager> _gameConfigs;
        uint64_t _requestsBefore = 0;
        PeakCounter _peaks;
    };

    TEST_F(DemoGuideClipTest, TheBadgeGrowsAndTurnsTealOnTheEasesOfItsKeys) {
        Run(FramesOf(0.5f));

        // Half way up the first second, along QuadOut for the size and SineInOut for the colour
        const float grown = 1.0f + (kBiggest - 1.0f) * Ease(EaseType::QuadOut, 0.5f);
        EXPECT_NEAR(BadgeTransform().GetScale2D().x, grown, kTolerance);
        EXPECT_NEAR(BadgeTransform().GetScale2D().y, grown, kTolerance);
        const Color color = BECore::Tests::Require(Node(kBadge).GetComponent<QuadRendererComponent>())._color;
        EXPECT_NEAR(color.r, 50, kColorTolerance) << "half way from blue (60, 120, 220) to teal (40, 190, 160)";
        EXPECT_NEAR(color.g, 155, kColorTolerance);
        EXPECT_NEAR(color.b, 190, kColorTolerance);

        Run(FramesOf(0.5f));
        EXPECT_NEAR(BadgeTransform().GetScale2D().x, kBiggest, kTolerance) << "the top of the pulse is at one second";
    }

    TEST_F(DemoGuideClipTest, TheArrowFlipsAtOneSecondAndNotBefore) {
        const SpriteRendererComponent& mark = BECore::Tests::Require(Node(kMark).GetComponent<SpriteRendererComponent>());
        Run(FramesOf(kPeak) - 1);
        EXPECT_FALSE(mark._flipX);
        Run(2);
        EXPECT_TRUE(mark._flipX);
    }

    TEST_F(DemoGuideClipTest, ThePeakEventIsHeardOnceAtOneSecondAndAgainInTheNextRound) {
        Run(FramesOf(kPeak) - 1);
        EXPECT_TRUE(_peaks.heard.empty());
        Run(2);
        ASSERT_EQ(_peaks.heard.size(), 1u);
        EXPECT_EQ(_peaks.heard.front().name, "Peak"_intern);
        EXPECT_EQ(_peaks.heard.front().value, 1.0f);
        EXPECT_EQ(_peaks.heard.front().clip, "DemoClipPulse"_intern);
        EXPECT_EQ(_peaks.heard.front().node, "Badge"_intern);

        Run(FramesOf(2.0f));
        EXPECT_EQ(_peaks.heard.size(), 2u) << "the clip loops every two seconds";
    }

    TEST_F(DemoGuideClipTest, TheNestedClipShakesTheBadgeFromOneSecondAtDoubleSpeed) {
        Run(FramesOf(kPeak) - 1);
        EXPECT_EQ(BadgeTransform().GetPosition2D().x, kBadgeX);
        Run(FramesOf(0.25f) + 1);
        EXPECT_NEAR(BadgeTransform().GetPosition2D().x, kWobbleX, kTolerance) << "a quarter second at speed 2 is half a second of the nested clip";
        Run(FramesOf(kWobbleEnd - kPeak - 0.25f));
        EXPECT_NEAR(BadgeTransform().GetPosition2D().x, kBadgeX, kTolerance) << "it ends at one and a half seconds, where it began";
    }

    TEST_F(DemoGuideClipTest, TheSparksFlyOnlyBetweenOneSecondAndThreeQuartersAfter) {
        EXPECT_FALSE(Emitter().IsEmitting());
        Run(FramesOf(kPeak) - 1);
        EXPECT_FALSE(Emitter().IsEmitting());
        Run(FramesOf(0.25f));
        EXPECT_TRUE(Emitter().IsEmitting());
        Run(FramesOf(kSparksEnd - kPeak - 0.25f) + 1);
        EXPECT_FALSE(Emitter().IsEmitting());
    }

    TEST_F(DemoGuideClipTest, TheBlipIsAskedForOnceAtOneSecondOnTheEffectsBusAtItsVolume) {
        Run(FramesOf(kPeak) - 1);
        EXPECT_EQ(SoundsAskedFor(), 0u);
        Run(2);
        ASSERT_EQ(SoundsAskedFor(), 1u);
        Vector<AudioPlayRecord> records;
        CoreManager::GetAudio().GetRecentPlays(records);
        const AudioPlayRecord& record = BECore::Tests::Require(records.empty() ? nullptr : &records.back());
        EXPECT_EQ(record.clip, PoolString::Intern(kSoundPath));
        EXPECT_EQ(record.bus, AudioBus::Sfx);
        EXPECT_EQ(record.volume, kSoundVolume);
    }

    TEST_F(DemoGuideClipTest, ContentValidateFindsNothingToSayAboutTheExample) {
        for (const IntrusivePtr<IComponent>& component : Node(kBadge).GetComponents()) {
            ComponentProblems problems;
            component->ReportProblems(Node(kBadge), problems);
            EXPECT_TRUE(problems.GetAll().empty()) << "a component of the badge";
        }
    }

}  // namespace BECore::Demo::Tests
