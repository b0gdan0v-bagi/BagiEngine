#include <BECore/Application/RunMode.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    static_assert(EnumUtils<RunMode>::Count() == 2);
    static_assert(EnumUtils<RunMode>::ToString(RunMode::Editor) == "Editor");
    static_assert(EnumUtils<RunMode>::ToString(RunMode::Play) == "Play");

    TEST(RunModeTest, CompileTimeChecks) {}

    namespace {

        /// The `type` of every <widget> in the config named @p configName.
        Vector<String> WidgetTypes(PoolString configName) {
            Vector<String> types;
            const XmlNode widgets = CoreManager::GetConfigManager().GetConfig(configName).GetChild("widgets");
            for (const XmlNode widget : widgets.Children()) {
                if (const auto type = widget.ParseAttribute<StringView>("type")) {
                    types.emplace_back(type->data(), type->size());
                }
            }
            return types;
        }

        bool Contains(const Vector<String>& types, const char* name) {
            return eastl::find(types.begin(), types.end(), name) != types.end();
        }

    }  // namespace

    TEST(RunModeTest, RequestedIsTheFilesModeWithoutAFlag) {
        const Vector<String> args{"--control", "--editorial", "--play=1", "--game"};
        EXPECT_EQ(RequestedRunMode(RunMode::Play, args), RunMode::Play);
        EXPECT_EQ(RequestedRunMode(RunMode::Editor, {}), RunMode::Editor);
    }

    TEST(RunModeTest, AFlagOverridesTheFile) {
        const Vector<String> editor{"--control", "--editor"};
        EXPECT_EQ(RequestedRunMode(RunMode::Play, editor), RunMode::Editor);
        const Vector<String> play{"--play"};
        EXPECT_EQ(RequestedRunMode(RunMode::Editor, play), RunMode::Play);
        const Vector<String> twice{"--editor", "--editor"};
        EXPECT_EQ(RequestedRunMode(RunMode::Play, twice), RunMode::Editor);
    }

    TEST(RunModeTest, BothFlagsAreAnError) {
        const Vector<String> args{"--play", "--editor"};
        const auto mode = RequestedRunMode(RunMode::Play, args);
        ASSERT_FALSE(mode.has_value());
        EXPECT_NE(mode.error().find("pick one"), String::npos);
    }

    TEST(RunModeTest, ResolveKeepsPlay) {
        EXPECT_EQ(ResolveRunMode(RunMode::Play), RunMode::Play);
    }

    // Editor survives only in a build that has the editor; otherwise it becomes Play (and logs one warning)
    TEST(RunModeTest, ResolveKeepsEditorOnlyInABuildWithTheEditor) {
        EXPECT_EQ(ResolveRunMode(RunMode::Editor), kEditorBuilt ? RunMode::Editor : RunMode::Play);
    }

    TEST(RunModeTest, OtherRunModeIsAnInvolution) {
        EXPECT_EQ(OtherRunMode(RunMode::Editor), RunMode::Play);
        EXPECT_EQ(OtherRunMode(RunMode::Play), RunMode::Editor);
        EXPECT_EQ(OtherRunMode(OtherRunMode(RunMode::Editor)), RunMode::Editor);
        EXPECT_EQ(OtherRunMode(OtherRunMode(RunMode::Play)), RunMode::Play);
    }

    namespace {
        constexpr SDL_Keymod kCtrlShift = SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT;
    }  // namespace

    TEST(RunModeTest, CtrlShiftEIsTheToggle) {
        EXPECT_TRUE(IsEditorToggle(SDLK_E, kCtrlShift, false));
    }

    TEST(RunModeTest, TheToggleTakesEitherCtrlAndEitherShift) {
        EXPECT_TRUE(IsEditorToggle(SDLK_E, SDL_KMOD_RCTRL | SDL_KMOD_LSHIFT, false));
        EXPECT_TRUE(IsEditorToggle(SDLK_E, SDL_KMOD_LCTRL | SDL_KMOD_RSHIFT, false));
        EXPECT_TRUE(IsEditorToggle(SDLK_E, SDL_KMOD_RCTRL | SDL_KMOD_RSHIFT, false));
    }

    TEST(RunModeTest, TheToggleIgnoresLockKeys) {
        EXPECT_TRUE(IsEditorToggle(SDLK_E, kCtrlShift | SDL_KMOD_CAPS | SDL_KMOD_NUM, false));
    }

    TEST(RunModeTest, ARepeatIsNotTheToggle) {
        EXPECT_FALSE(IsEditorToggle(SDLK_E, kCtrlShift, true));
    }

    TEST(RunModeTest, OtherChordsAreNotTheToggle) {
        EXPECT_FALSE(IsEditorToggle(SDLK_E, SDL_KMOD_NONE, false));
        EXPECT_FALSE(IsEditorToggle(SDLK_E, SDL_KMOD_LCTRL, false));
        EXPECT_FALSE(IsEditorToggle(SDLK_E, SDL_KMOD_LSHIFT, false));
        EXPECT_FALSE(IsEditorToggle(SDLK_Q, kCtrlShift, false));
        EXPECT_FALSE(IsEditorToggle(SDLK_E, kCtrlShift | SDL_KMOD_LALT, false));
        EXPECT_FALSE(IsEditorToggle(SDLK_E, kCtrlShift | SDL_KMOD_RALT, false));
        EXPECT_FALSE(IsEditorToggle(SDLK_E, SDL_KMOD_LGUI | SDL_KMOD_LSHIFT, false));
        EXPECT_FALSE(IsEditorToggle(SDLK_E, kCtrlShift | SDL_KMOD_LGUI, false));
    }

    TEST(RunModeTest, EachModeHasItsOwnWidgetsConfig) {
        EXPECT_EQ(GetWidgetsConfigName(RunMode::Editor), "WidgetsConfig"_intern);
        EXPECT_EQ(GetWidgetsConfigName(RunMode::Play), "PlayWidgetsConfig"_intern);
    }

    /// The engine's own configs: they pin what each mode creates.
    class RunModeConfigTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(RunModeConfigTest, EditorModeKeepsTheViewportAndTheEditors) {
        const auto types = WidgetTypes(GetWidgetsConfigName(RunMode::Editor));
        EXPECT_TRUE(Contains(types, "ImGuiWidget"));
        EXPECT_TRUE(Contains(types, "ViewportWidget"));
        EXPECT_TRUE(Contains(types, "SceneEditorWidget"));
        EXPECT_FALSE(Contains(types, "SceneRenderWidget"));
    }

    TEST_F(RunModeConfigTest, PlayModeDrawsTheSceneWithoutImGui) {
        const auto types = WidgetTypes(GetWidgetsConfigName(RunMode::Play));
        EXPECT_FALSE(Contains(types, "ClearScreenWidget"));
        EXPECT_TRUE(Contains(types, "SceneRenderWidget"));
        EXPECT_FALSE(Contains(types, "ImGuiWidget"));
        EXPECT_FALSE(Contains(types, "ViewportWidget"));
        EXPECT_FALSE(Contains(types, "SceneEditorWidget"));
    }

}  // namespace BECore::Tests
