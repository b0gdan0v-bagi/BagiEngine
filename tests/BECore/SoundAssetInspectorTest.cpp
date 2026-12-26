#include <BECore/AssetViewTestSupport.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/AudioTestSupport.h>
#include <BECore/FakeAudioBackend.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Widgets/AssetInspector/SoundAssetInspector.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kClick = "assets/inspected_click.wav";
        constexpr uint32_t kRate = 8000;
        constexpr uint8_t kChannels = 2;
        constexpr const char* kLoadFailure = "could not be loaded";
        constexpr const char* kBusMuted = "The Ui bus is muted";
        constexpr const char* kMasterMuted = "The master volume is muted";

        IntrusivePtr<AudioClip> MakeClip(uint32_t seconds) {
            DecodedAudio audio;
            audio.format = AudioFormat{kRate, kChannels};
            audio.samples.assign(static_cast<size_t>(kRate) * kChannels * seconds, 0.0f);
            return AudioClip::Create(PoolString::Intern(kClick), std::move(audio));
        }

    }  // namespace

    /// The sound window over the core's audio with a fake backend
    class SoundAssetInspectorTest : public AssetViewTest {
    protected:
        void SetUp() override {
            AssetViewTest::SetUp();
            WriteFile(_dir / kClick, "x");
            _settings = CoreManager::GetAudio().GetSettings();
            _backend = New<FakeAudioBackend>();
            CoreManager::GetAudio().SetBackend(_backend);
            ASSERT_TRUE(CoreManager::GetAudio().GetBackend());
        }

        void TearDown() override {
            AssetViewTest::TearDown();
            CoreManager::GetAudio().ApplySettings(_settings);
            CoreManager::GetAudio().Shutdown();
        }

        static uint32_t Playing() {
            return CoreManager::GetAudio().GetPlayingCount();
        }

        AudioSettings _settings;
        IntrusivePtr<FakeAudioBackend> _backend;
    };

    TEST_F(SoundAssetInspectorTest, TheWindowShowsTheFormatAndPlaysAndStopsOnTheUiBus) {
        Cache(kClick, MakeClip(1));
        const AssetInspectorWindow& window = Open(kClick);
        EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(SoundAssetInspector::kId).ToStringView());
        const String shown = Shown();
        EXPECT_NE(shown.find("Duration: 1.00 s"), String::npos) << shown.c_str();
        EXPECT_NE(shown.find("Rate: 8000 Hz"), String::npos) << shown.c_str();
        EXPECT_NE(shown.find("Channels: 2"), String::npos) << shown.c_str();
        EXPECT_EQ(Playing(), 0u) << "a window plays nothing by itself";

        Click(kClick, "Play");
        EXPECT_EQ(Playing(), 1u);
        EXPECT_EQ(LastRecord(CoreManager::GetAudio()).bus, AudioBus::Ui);
        Click(kClick, "Play");
        EXPECT_EQ(Playing(), 1u) << "a second Play starts the sound again, not a second one";
        Click(kClick, "Stop");
        EXPECT_EQ(Playing(), 0u);
    }

    TEST_F(SoundAssetInspectorTest, AChangeOfTheFileAClosedWindowAndTheEndOfTheEditorStopTheSound) {
        Cache(kClick, MakeClip(1));
        Open(kClick);

        Click(kClick, "Play");
        ASSERT_EQ(Playing(), 1u);
        _replacement = MakeClip(2);
        ChangeFiles();
        EXPECT_EQ(Playing(), 0u);
        EXPECT_TRUE(Shows("Duration: 2.00 s"));

        Click(kClick, "Play");
        ASSERT_EQ(Playing(), 1u);
        Close(kClick);
        EXPECT_EQ(Playing(), 0u);

        Open(kClick);
        Click(kClick, "Play");
        ASSERT_EQ(Playing(), 1u);
        _widget.Reset();
        EXPECT_EQ(Playing(), 0u);
    }

    TEST_F(SoundAssetInspectorTest, AMutedBusOrMasterSaysSo) {
        Cache(kClick, MakeClip(1));
        Open(kClick);
        EXPECT_FALSE(Shows(kBusMuted));
        EXPECT_FALSE(Shows(kMasterMuted));

        CoreManager::GetAudio().SetBusMuted(AudioBus::Ui, true);
        EXPECT_TRUE(Shows(kBusMuted));
        CoreManager::GetAudio().SetBusMuted(AudioBus::Ui, false);
        CoreManager::GetAudio().SetMasterMuted(true);
        EXPECT_TRUE(Shows(kMasterMuted));
        EXPECT_FALSE(Shows(kBusMuted));
    }

    TEST_F(SoundAssetInspectorTest, AFailedLoadIsALineAndIsTriedAgainAfterAChange) {
        // The file is no sound and nothing is cached, so the load fails
        Open(kClick);
        EXPECT_TRUE(Shows(kLoadFailure));

        _replacement = MakeClip(1);
        ChangeFiles();
        EXPECT_FALSE(Shows(kLoadFailure));
        EXPECT_TRUE(Shows("Duration: 1.00 s"));
    }

    TEST_F(SoundAssetInspectorTest, SteadyFramesAllocateNothing) {
        Cache(kClick, MakeClip(1));
        Open(kClick);
        Click(kClick, "Play");
        // The pointer rests on the button, so its tooltip comes after the hover delay: the steady frame is the one that shows it
        const ImGuiStyle& style = ImGui::GetStyle();
        for (float waited = 0.0f; waited < style.HoverStationaryDelay + style.HoverDelayNormal; waited += kFrameSeconds) {
            Frame();
        }
        Settle();
        const ImGuiWindow* const tooltip = ImGui::FindWindowByName("##Tooltip_00");
        ASSERT_TRUE(tooltip != nullptr && tooltip->Active);
        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
