// The model of the Theme Editor panel over a content root and a running table of its own: what reaches the table and when,
// what Save writes and refuses, and what a change from elsewhere does.

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIThemes.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/UITestSupport.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ThemeEditor/ThemeEditorPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFile = R"(<UIThemes default="night">
  <!-- the demo -->
  <theme id="night">
    <color name="plate" value="#242834" />
    <color name="text" value="#f0f0f0" />
    <color name="accent" value="40,90,60,255" />
  </theme>
  <theme id="day">
    <color name="plate" value="#e8e8e0" />
    <color name="text" value="#202020" />
  </theme>
  <contrast text="text" on="plate" min="4.5" />
  <contrast text="accent" on="plate" min="3" />
  <contrast text="ghost" on="plate" />
</UIThemes>
)";

        constexpr Color kNightPlate{36, 40, 52, 255};
        constexpr Color kDayPlate{232, 232, 224, 255};
        constexpr Color kRed{255, 0, 0, 255};
        constexpr Color kBlue{0, 0, 255, 255};
        constexpr int kSteadyFrames = 10;

        struct Toasts : SubscriptionHolder {
            Toasts() {
                Subscribe<EditorToastEvent, &Toasts::OnToast>(this);
            }

            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }

            Vector<String> texts;
        };

        bool Equal(Optional<Color> a, const Color& b) {
            return a && ColorsEqual(*a, b);
        }

        /// The model over a content root of its own and the table it was told to use; a derived fixture picks the table
        class ThemeEditorModelFixture : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeEmptyDirectory(_root);
                MakeDirectory(_root / "config");
            }

            void TearDown() override {
                _model = {};
                RemoveDirectory(_root);
            }

            [[nodiscard]] Path ThemeFile() const {
                return _root / "config" / "UIThemes.xml";
            }

            /// Mounts the root as it is now, loads the running table as a game does and makes the model
            void Start(UIThemes& table) {
                _files.AddContentRoot(_root);
                _files.Initialize();
                _configs.Initialize();
                if (_configs.HasConfig("UIThemes"_intern)) {
                    table.LoadFromXml(_configs.GetConfig("UIThemes"_intern));
                }
                _table = &table;
                _model = New<ThemeEditorPanelModel>();
                _model->SetServices(_configs, _files, table);
                _model->Initialize();
                _model->Update();
            }

            ThemeEditorPanelView& View() {
                return _model->GetView();
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), argument));
            }

            void Pick(PoolString theme) {
                const auto it = eastl::find(_model->GetDocument().GetThemes().begin(), _model->GetDocument().GetThemes().end(), theme);
                ASSERT_NE(it, _model->GetDocument().GetThemes().end());
                View().themeIndex = static_cast<int32_t>(it - _model->GetDocument().GetThemes().begin());
                _model->Update();
            }

            /// The colour the running table gives @p token in @p theme, with the fallback to the default theme; nothing when there is none
            Optional<Color> Running(PoolString theme, StringView token) {
                const PoolString before = _table->GetTheme();
                if (!_table->SetTheme(theme)) {
                    return std::nullopt;
                }
                const Optional<Color> found = _table->Find(token);
                _table->SetTheme(before);
                return found;
            }

            Path _root = TestTempDirectory("theme_editor_panel");
            FileSystem _files;
            ConfigManager _configs{_files};
            UIThemes* _table = nullptr;
            IntrusivePtr<ThemeEditorPanelModel> _model;
        };

        class ThemeEditorPanelModelTest : public ThemeEditorModelFixture {
        protected:
            void StartWithFile(StringView text = kFile) {
                WriteFile(ThemeFile(), text);
                Start(_own);
            }

            UIThemes _own;
        };

        TEST_F(ThemeEditorPanelModelTest, AGameWithoutAThemeFileGivesAnEmptyViewAndNoError) {
            const LogRecorder log;

            Start(_own);
            _model->OnOpenChanged(true);
            Run(EditorCommandIds::kThemeEditorSave);
            Run(EditorCommandIds::kThemeEditorDuplicate);
            Run(EditorCommandIds::kThemeEditorSetColor, "plate #112233");
            LogEvent::Flush();

            EXPECT_FALSE(View().loaded);
            EXPECT_FALSE(View().message.empty());
            EXPECT_TRUE(View().themes.empty());
            EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        }

        TEST_F(ThemeEditorPanelModelTest, AFileThatDoesNotParseGivesItsError) {
            StartWithFile("<UIThemes><theme");

            EXPECT_FALSE(View().loaded);
            EXPECT_NE(View().message.find("config/UIThemes.xml:"), String::npos) << View().message.c_str();
        }

        TEST_F(ThemeEditorPanelModelTest, TheViewListsTheThemesAndShowsTheCurrentOne) {
            StartWithFile();

            ASSERT_TRUE(View().loaded);
            EXPECT_EQ(View().themes, (Vector<String>{"night", "day"}));
            EXPECT_EQ(View().themeIndex, 0);
            EXPECT_EQ(_model->GetShownTheme(), "night"_intern);
            EXPECT_FALSE(View().dirty);
            EXPECT_FALSE(View().canSave);
        }

        TEST_F(ThemeEditorPanelModelTest, AColourReachesTheRunningTableAtOnceAndTheFileOnlyAtSave) {
            StartWithFile();

            EXPECT_TRUE(_model->SetColor("plate", kRed));
            Pick("day"_intern);
            EXPECT_TRUE(_model->SetColor("plate", kBlue));

            // "night" is current: the edit of "day" is in the table, though it is not drawn
            EXPECT_TRUE(Equal(_table->Find("plate"), kBlue)) << "the panel showed 'day', which is the current theme now";
            EXPECT_TRUE(Equal(Running("night"_intern, "plate"), kRed));
            EXPECT_TRUE(Equal(Running("day"_intern, "plate"), kBlue));
            EXPECT_TRUE(View().dirty);
            EXPECT_TRUE(View().canSave);
            EXPECT_EQ(ReadFile(ThemeFile()), kFile);
        }

        TEST_F(ThemeEditorPanelModelTest, SetColorOfATokenTheThemeLacksDefinesItThere) {
            StartWithFile();
            Pick("day"_intern);

            EXPECT_TRUE(_model->SetColor("accent", kRed));

            EXPECT_TRUE(_table->HasToken("day"_intern, "accent"));
            EXPECT_TRUE(Equal(Running("day"_intern, "accent"), kRed));
            EXPECT_FALSE(_model->SetColor("nobody-has-it", kRed));
        }

        TEST_F(ThemeEditorPanelModelTest, TheSetColorCommandTakesATokenAndAColour) {
            StartWithFile();
            const Toasts toasts;

            Run(EditorCommandIds::kThemeEditorSetColor, "plate #112233");
            EXPECT_TRUE(Equal(Running("night"_intern, "plate"), Color{0x11, 0x22, 0x33, 255}));
            EXPECT_TRUE(toasts.texts.empty());

            Run(EditorCommandIds::kThemeEditorSetColor, "plate nonsense");
            Run(EditorCommandIds::kThemeEditorSetColor, "nobody #112233");
            Run(EditorCommandIds::kThemeEditorSetColor, "plate");
            EXPECT_EQ(toasts.texts.size(), 3u);
        }

        TEST_F(ThemeEditorPanelModelTest, TheShownThemeIsTheCurrentOneAndTheGamesSwitchIsFollowed) {
            StartWithFile();

            Pick("day"_intern);
            EXPECT_EQ(_table->GetTheme(), "day"_intern);

            _table->SetTheme("night"_intern);
            _model->Update();
            EXPECT_EQ(View().themeIndex, 0);
            EXPECT_EQ(_model->GetShownTheme(), "night"_intern);
        }

        TEST_F(ThemeEditorPanelModelTest, DuplicateMakesAThemeWithTheColoursOfTheShownOneAndShowsIt) {
            StartWithFile();
            _model->SetColor("accent", kRed);
            View().newThemeName = "copy";

            Run(EditorCommandIds::kThemeEditorDuplicate);

            EXPECT_EQ(View().themes, (Vector<String>{"night", "day", "copy"}));
            EXPECT_EQ(_model->GetShownTheme(), "copy"_intern);
            EXPECT_EQ(_table->GetTheme(), "copy"_intern);
            EXPECT_TRUE(Equal(Running("copy"_intern, "plate"), kNightPlate));
            EXPECT_TRUE(Equal(Running("copy"_intern, "accent"), kRed));
            EXPECT_TRUE(View().newThemeName.empty());
            EXPECT_TRUE(View().dirty);
        }

        TEST_F(ThemeEditorPanelModelTest, DuplicateRefusesABadOrUsedNameWithAMessage) {
            StartWithFile();
            const Toasts toasts;

            View().newThemeName = "day";
            Run(EditorCommandIds::kThemeEditorDuplicate);
            View().newThemeName = "not an id";
            Run(EditorCommandIds::kThemeEditorDuplicate);
            View().newThemeName = "";
            Run(EditorCommandIds::kThemeEditorDuplicate);

            EXPECT_EQ(toasts.texts.size(), 3u);
            EXPECT_EQ(View().themes.size(), 2u);
            EXPECT_FALSE(View().dirty);
            EXPECT_EQ(View().newThemeName, "") << "the name stays for the person to fix";
        }

        TEST_F(ThemeEditorPanelModelTest, RevertPutsBackTheColoursTheTokensTheThemesAndTheTheme) {
            StartWithFile();
            _model->SetColor("plate", kRed);
            Pick("day"_intern);
            _model->SetColor("accent", kBlue);
            View().newThemeName = "copy";
            Run(EditorCommandIds::kThemeEditorDuplicate);

            Run(EditorCommandIds::kThemeEditorRevert);

            EXPECT_TRUE(Equal(Running("night"_intern, "plate"), kNightPlate));
            EXPECT_FALSE(_table->HasToken("day"_intern, "accent"));
            EXPECT_FALSE(_table->HasTheme("copy"_intern));
            EXPECT_EQ(_table->GetThemes().size(), 2u);
            EXPECT_EQ(_table->GetTheme(), "night"_intern);
            EXPECT_EQ(View().themes, (Vector<String>{"night", "day"}));
            EXPECT_EQ(_model->GetShownTheme(), "night"_intern);
            EXPECT_FALSE(View().dirty);
            EXPECT_EQ(ReadFile(ThemeFile()), kFile);
        }

        TEST_F(ThemeEditorPanelModelTest, RevertLeavesAThemeTheGameChoseSince) {
            StartWithFile();
            Pick("day"_intern);
            _table->SetTheme("night"_intern);
            _table->Set("dusk"_intern, "plate", kRed);
            _table->SetTheme("dusk"_intern);

            Run(EditorCommandIds::kThemeEditorRevert);

            EXPECT_EQ(_table->GetTheme(), "dusk"_intern);
        }

        TEST_F(ThemeEditorPanelModelTest, SaveWritesWhatTheDocumentGivesAndASecondSaveDoesNothing) {
            StartWithFile();
            _model->SetColor("plate", kRed);
            View().newThemeName = "copy";
            Run(EditorCommandIds::kThemeEditorDuplicate);
            String expected;
            String error;
            ASSERT_TRUE(_model->GetDocument().BuildText(expected, error)) << error.c_str();
            ASSERT_NE(expected, kFile);

            Run(EditorCommandIds::kThemeEditorSave);

            EXPECT_EQ(ReadFile(ThemeFile()), expected);
            EXPECT_FALSE(View().dirty);
            EXPECT_FALSE(View().canSave);
            // The theme the panel made is the file's now, and stays in the table
            EXPECT_TRUE(_table->HasTheme("copy"_intern));
            EXPECT_TRUE(Equal(Running("night"_intern, "plate"), kRed));
            EXPECT_EQ(View().themes, (Vector<String>{"night", "day", "copy"}));

            const Toasts toasts;
            Run(EditorCommandIds::kThemeEditorSave);
            EXPECT_EQ(ReadFile(ThemeFile()), expected);
            EXPECT_TRUE(toasts.texts.empty());
        }

        TEST_F(ThemeEditorPanelModelTest, SaveRefusesToWriteOverAChangeItHasNotRead) {
            StartWithFile();
            _model->SetColor("plate", kRed);
            String other{kFile};
            other.replace(other.find("the demo"), 8, "THE DEMO");
            WriteFile(ThemeFile(), other);
            const Toasts toasts;

            Run(EditorCommandIds::kThemeEditorSave);

            EXPECT_EQ(ReadFile(ThemeFile()), other);
            EXPECT_TRUE(View().dirty);
            EXPECT_EQ(toasts.texts.size(), 1u);
        }

        TEST_F(ThemeEditorPanelModelTest, SaveWaitsWhileAnotherEditorHasUnsavedEditsOfTheFile) {
            StartWithFile();
            _model->SetColor("plate", kRed);
            // Registered after the model, as the Config Editor is: the model's own row of the file would hide it
            EditorDocumentsHandle other = CoreManager::GetEditorDocuments().Add([](Vector<EditorDocumentState>& out) {
                EditorDocumentState themes;
                themes.id = "config:UIThemes";
                themes.dirty = true;
                themes.path = "config/UIThemes.xml";
                out.push_back(eastl::move(themes));
            });
            const Toasts toasts;

            Run(EditorCommandIds::kThemeEditorSave);

            EXPECT_EQ(ReadFile(ThemeFile()), kFile);
            EXPECT_TRUE(View().dirty);
            EXPECT_EQ(toasts.texts.size(), 1u);

            other.Reset();
            Run(EditorCommandIds::kThemeEditorSave);

            EXPECT_NE(ReadFile(ThemeFile()), kFile);
        }

        TEST_F(ThemeEditorPanelModelTest, AFileChangedElsewhereDropsTheEditsWithANotice) {
            StartWithFile();
            _model->SetColor("plate", kRed);
            View().newThemeName = "copy";
            Run(EditorCommandIds::kThemeEditorDuplicate);

            String other{kFile};
            other.replace(other.find("#202020"), 7, "#303030");
            WriteFile(ThemeFile(), other);
            ASSERT_TRUE(_configs.ReloadConfig("UIThemes"_intern));
            _model->Update();

            EXPECT_TRUE(View().changedOnDisk);
            EXPECT_FALSE(View().dirty);
            EXPECT_TRUE(Equal(Running("night"_intern, "plate"), kNightPlate));
            EXPECT_FALSE(_table->HasTheme("copy"_intern));
            EXPECT_EQ(View().themes, (Vector<String>{"night", "day"}));
            EXPECT_TRUE(Equal(Running("day"_intern, "text"), Color{0x30, 0x30, 0x30, 255})) << "what the other editor wrote is shown";
        }

        TEST_F(ThemeEditorPanelModelTest, AFileThatTurnsUnreadableKeepsTheUnsavedEdits) {
            StartWithFile();
            _model->SetColor("plate", kRed);
            const auto expectKept = [&] {
                _model->Update();
                EXPECT_TRUE(View().loaded);
                EXPECT_TRUE(View().dirty);
                EXPECT_TRUE(View().fileBroken);
                EXPECT_NE(View().message.find("config/UIThemes.xml"), String::npos) << View().message.c_str();
                EXPECT_TRUE(Equal(_model->GetDocument().GetColor("night"_intern, "plate"), kRed));
                EXPECT_TRUE(Equal(Running("night"_intern, "plate"), kRed));
            };
            const Toasts toasts;

            const String wrongRoot = "<Themes/>\n";
            WriteFile(ThemeFile(), wrongRoot);
            ASSERT_TRUE(_configs.ReloadConfig("UIThemes"_intern));
            expectKept();
            Run(EditorCommandIds::kThemeEditorSave);
            EXPECT_EQ(ReadFile(ThemeFile()), wrongRoot);

            RemoveFileIfPresent(ThemeFile());
            _configs.NotifyConfigChanged("UIThemes"_intern);
            expectKept();
            Run(EditorCommandIds::kThemeEditorSave);
            EXPECT_FALSE(PathExists(ThemeFile()));
            EXPECT_EQ(toasts.texts.size(), 2u);

            WriteFile(ThemeFile(), kFile);
            ASSERT_TRUE(_configs.ReloadConfig("UIThemes"_intern));
            _model->Update();
            EXPECT_FALSE(View().fileBroken);
            EXPECT_TRUE(View().message.empty());
            EXPECT_TRUE(View().dirty);
        }

        TEST_F(ThemeEditorPanelModelTest, TheContrastTableMarksAFailingPairAndTellsAMissingToken) {
            StartWithFile();

            ASSERT_EQ(View().pairs.size(), 3u);
            EXPECT_FALSE(View().pairs.empty());
            EXPECT_EQ(View().pairs[0].result, "Pass");
            EXPECT_EQ(View().pairs[1].result, "Fail");
            EXPECT_EQ(View().pairs[1].min, "3");
            EXPECT_EQ(View().pairs[1].ratio, "1.83");
            EXPECT_FALSE(View().pairs[1].passes);
            EXPECT_NE(View().pairs[2].result.find("ghost"), String::npos);
            EXPECT_TRUE(View().pairs[2].ratio.empty());
            EXPECT_EQ(View().failingCount, 1);

            // "day" has no `accent`: the default theme's shows on its plate, which passes
            Pick("day"_intern);
            EXPECT_EQ(View().pairs[1].result, "Pass");
            EXPECT_EQ(View().failingCount, 0);

            _model->SetColor("text", Color{230, 230, 220, 255});
            _model->Update();
            EXPECT_EQ(View().pairs[0].result, "Fail");
            EXPECT_EQ(View().failingCount, 1);
        }

        TEST_F(ThemeEditorPanelModelTest, AFileWithNoPairsSaysSo) {
            StartWithFile("<UIThemes><theme id=\"a\"><color name=\"x\" value=\"1,1,1,255\"/></theme></UIThemes>");

            EXPECT_TRUE(View().pairs.empty());
            EXPECT_TRUE(View().pairs.empty());
        }

        TEST_F(ThemeEditorPanelModelTest, ADyingPanelGivesTheTableAndTheThemeBack) {
            StartWithFile();
            _model->SetColor("plate", kRed);
            Pick("day"_intern);
            View().newThemeName = "copy";
            Run(EditorCommandIds::kThemeEditorDuplicate);

            _model = {};

            EXPECT_TRUE(Equal(Running("night"_intern, "plate"), kNightPlate));
            EXPECT_FALSE(_table->HasTheme("copy"_intern));
            EXPECT_EQ(_table->GetTheme(), "night"_intern);
        }

        TEST_F(ThemeEditorPanelModelTest, ADyingPanelLeavesAThemeTheGameChoseSince) {
            StartWithFile();
            Pick("day"_intern);
            _table->Set("dusk"_intern, "plate", kRed);
            _table->SetTheme("dusk"_intern);

            _model = {};

            EXPECT_EQ(_table->GetTheme(), "dusk"_intern);
        }

        TEST_F(ThemeEditorPanelModelTest, ASettledFrameAllocatesNothing) {
            StartWithFile();
            _model->SetColor("text", kRed);
            Pick("day"_intern);
            _model->Update();

            ExpectNoAllocations([&] {
                for (int i = 0; i < kSteadyFrames; ++i) {
                    _model->Update();
                }
            });
        }

        constexpr const char* kPlateScreenXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Plate" x="10" y="10" width="100" height="40" color="@plate"/>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// The model over the engine's own table, which an open screen resolves its `@tokens` from
        class ThemeEditorLiveTest : public UISceneFixture {
        protected:
            void SetUp() override {
                UISceneFixture::SetUp();
                MakeEmptyDirectory(_root);
                MakeDirectory(_root / "config");
                WriteFile(_root / "config" / "UIThemes.xml", kFile);
                _files.AddContentRoot(_root);
                _files.Initialize();
                _configs.Initialize();
                CoreManager::GetUIThemes().LoadFromXml(_configs.GetConfig("UIThemes"_intern));
                ASSERT_NO_FATAL_FAILURE(LoadScene(kPlateScreenXml));
                _model = New<ThemeEditorPanelModel>();
                _model->SetServices(_configs, _files, CoreManager::GetUIThemes());
                _model->Initialize();
                _model->Update();
            }

            void TearDown() override {
                _model = {};
                RemoveDirectory(_root);
                UISceneFixture::TearDown();
            }

            [[nodiscard]] Color PlateColor() {
                Draw();
                for (const DrawCall& call : _renderer->calls) {
                    if (call.kind == DrawKind::Rect && call.rect.x == 10.0f && call.rect.y == 10.0f) {
                        return call.color;
                    }
                }
                return {};
            }

            Path _root = TestTempDirectory("theme_editor_live");
            FileSystem _files;
            ConfigManager _configs{_files};
            IntrusivePtr<ThemeEditorPanelModel> _model;
        };

        TEST_F(ThemeEditorLiveTest, AnOpenScreenHasTheNewColourAtTheNextDraw) {
            EXPECT_TRUE(ColorsEqual(PlateColor(), kNightPlate));

            ASSERT_TRUE(_model->SetColor("plate", kRed));

            EXPECT_TRUE(ColorsEqual(PlateColor(), kRed));
        }

        TEST_F(ThemeEditorLiveTest, ATokenOfAThemeThatWasNotCurrentShowsOnceTheThemeIsChosen) {
            ASSERT_TRUE(ColorsEqual(PlateColor(), kNightPlate));
            _model->GetView().themeIndex = 1;
            _model->Update();
            EXPECT_TRUE(ColorsEqual(PlateColor(), kDayPlate)) << "switching the theme recolours the screen";

            ASSERT_TRUE(_model->SetColor("plate", kBlue));
            EXPECT_TRUE(ColorsEqual(PlateColor(), kBlue));

            _model->GetView().themeIndex = 0;
            _model->Update();
            EXPECT_TRUE(ColorsEqual(PlateColor(), kNightPlate));
        }

        TEST_F(ThemeEditorLiveTest, RevertRecoloursTheScreenBack) {
            _model->SetColor("plate", kRed);
            ASSERT_TRUE(ColorsEqual(PlateColor(), kRed));

            EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kThemeEditorRevert).ToStringView(), {}));

            EXPECT_TRUE(ColorsEqual(PlateColor(), kNightPlate));
        }

    }  // namespace

}  // namespace BECore::Tests
