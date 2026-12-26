// `bagi.audio`, `bagi.theme` and `bagi.quality` of a script (LuauHost/LuauAppCalls): the sound levels, the UI theme and the 3D quality of the core's services

#include <BECore/Audio/AudioManager.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Math/Color.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// `refused(code, call)` asserts that the call raises the error of that code
        constexpr StringView kRefused = "local function refused(code, call) local ok, message = pcall(call) assert(not ok, 'accepted') assert(string.find(message, code, 1, true), message) end\n";

        class LuauAppCallsTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _saved = CoreManager::GetAudio().GetSettings();
                CoreManager::GetAudio().ApplySettings(AudioSettings{});
                CoreManager::GetUIThemes().Clear();
            }

            void TearDown() override {
                CoreManager::GetAudio().ApplySettings(_saved);
                CoreManager::GetUIThemes().Clear();
            }

            static void AddThemes() {
                UIThemes& themes = CoreManager::GetUIThemes();
                themes.Set("light"_intern, "primary", Color{255, 255, 255, 255});
                themes.Set("dark"_intern, "primary", Color{0, 0, 0, 255});
            }

            void Run(StringView source) {
                const auto result = _vm.Run("app", source);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            void RunRefused(StringView source) {
                String text(kRefused);
                text.append(source.begin(), source.end());
                Run(text);
            }

            AudioSettings _saved;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

        class LuauBackTest : public ScriptSceneTest {
        protected:
            LuauBackTest() : ScriptSceneTest("script_back") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                CoreManager::GetLifecycle().Reset();
            }
        };

    }  // namespace

    TEST_F(LuauAppCallsTest, AScriptSetsTheLevelsAndTheMutesOfTheMixer) {
        Run(R"(
            assert(bagi.audio.volume("master") == 1 and bagi.audio.muted("music") == false)
            bagi.audio.setVolume("master", 0.5)
            bagi.audio.setVolume("music", 0.25)
            bagi.audio.setVolume("sfx", 7)
            bagi.audio.setVolume("ui", -1)
            bagi.audio.setMuted("music", true)
            assert(bagi.audio.volume("master") == 0.5 and bagi.audio.volume("music") == 0.25)
            assert(bagi.audio.volume("sfx") == 1 and bagi.audio.volume("ui") == 0)
            assert(bagi.audio.muted("music") == true and bagi.audio.muted("master") == false)
        )");

        const AudioSettings& settings = CoreManager::GetAudio().GetSettings();
        EXPECT_EQ(settings._master._volume, 0.5f);
        EXPECT_EQ(settings.LevelOf(AudioBus::Music)._volume, 0.25f);
        EXPECT_TRUE(settings.LevelOf(AudioBus::Music)._muted);
        EXPECT_EQ(settings.LevelOf(AudioBus::Ui)._volume, 0.0f);
    }

    TEST_F(LuauAppCallsTest, AWrongLevelChangesNothing) {
        const uint64_t revision = CoreManager::GetAudio().GetLevelsRevision();

        RunRefused(R"(
            refused("not_found", function() bagi.audio.volume("Music") end)
            refused("not_found", function() bagi.audio.setVolume("voice", 0.5) end)
            refused("not_found", function() bagi.audio.setMuted("", true) end)
            refused("bad_arguments", function() bagi.audio.volume(1) end)
            refused("bad_arguments", function() bagi.audio.setVolume("music", "0.5") end)
            refused("bad_arguments", function() bagi.audio.setVolume("music", 0 / 0) end)
            refused("bad_arguments", function() bagi.audio.setVolume("music", math.huge) end)
            refused("bad_arguments", function() bagi.audio.setVolume("music") end)
            refused("bad_arguments", function() bagi.audio.setMuted("music", 1) end)
            refused("bad_arguments", function() bagi.audio.muted() end)
        )");

        EXPECT_EQ(CoreManager::GetAudio().GetLevelsRevision(), revision);
    }

    TEST_F(LuauAppCallsTest, AScriptSwitchesTheThemeByItsName) {
        AddThemes();

        Run(R"(
            assert(bagi.theme.get() == "light")
            bagi.theme.set("dark")
            assert(bagi.theme.get() == "dark")
        )");

        EXPECT_EQ(CoreManager::GetUIThemes().GetTheme(), "dark"_intern);
    }

    TEST_F(LuauAppCallsTest, AnUnknownThemeIsAnErrorAndAnAppWithoutThemesHasNone) {
        Run(R"(assert(bagi.theme.get() == ""))");
        AddThemes();

        const String unknown = FreshText("script_theme");

        RunRefused(Format(R"(
            refused("not_found", function() bagi.theme.set("{}") end)
            refused("bad_arguments", function() bagi.theme.set() end)
            refused("bad_arguments", function() bagi.theme.set(2) end)
        )",
                          unknown));

        EXPECT_EQ(CoreManager::GetUIThemes().GetTheme(), "light"_intern);
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value()) << "a name from a script is not interned";
    }

    TEST_F(LuauAppCallsTest, AScriptReadsAndSetsTheQualityLevel) {
        RenderQuality& quality = CoreManager::GetRenderQuality();
        const QualityLevel before = quality.GetLevel();
        const ScopeGuard restore([&] { quality.SetLevel(before); });
        quality.SetLevel(QualityLevel::Medium);
        const String unknown = FreshText("script_quality");

        Run(R"(
            assert(bagi.quality.get() == "medium")
            bagi.quality.set("low")
            assert(bagi.quality.get() == "low")
        )");
        RunRefused(Format(R"(
            refused("not_found", function() bagi.quality.set("{}") end)
            refused("bad_arguments", function() bagi.quality.set() end)
            refused("bad_arguments", function() bagi.quality.set(2) end)
        )",
                          unknown));

        EXPECT_EQ(quality.GetLevel(), QualityLevel::Low);
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value()) << "a name from a script is not interned";
    }

    TEST_F(LuauBackTest, AScriptThatTakesBackKeepsTheAppFromQuittingOnce) {
        WriteScript("back.luau", R"(
function S:start()
    self.open = true
    self:on("BackEvent", function(self)
        if self.open then
            self.open = false
            self:note(tostring(bagi.takeBack()) .. " " .. tostring(bagi.takeBack()))
        end
    end)
end)");
        Load(ScriptNode("Actor", "back.luau"));
        Frame();

        EXPECT_TRUE(CoreManager::GetLifecycle().HandleBack());
        EXPECT_EQ(TakeNotes(), "true false");

        EXPECT_FALSE(CoreManager::GetLifecycle().HandleBack());
        EXPECT_EQ(Script("Actor")._error, "");
    }

}  // namespace BECore::Tests
