#include <BECore/AssetInspectorProbe.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorRegistry.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/AssetInspector/ConfigAssetInspector.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1600.0f, 900.0f};
        constexpr ImVec2 kDetailSize{590.0f, 890.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kPauseFrames = 30;  // longer than ImGui's double click time
        constexpr int kSteadyFrames = 8;

        const PoolString kText = "InspectedTextConfig"_intern;
        const PoolString kTyped = "LoggerConfig"_intern;
        constexpr const char* kTextFile = "config/InspectedTextConfig.xml";
        constexpr const char* kTypedFile = "config/LoggerConfig.xml";
        constexpr const char* kSpriteFile = "config/TextureLibrary.xml";
        constexpr const char* kLateFile = "config/LateConfig.xml";
        constexpr const char* kSceneFile = "config/SceneConfig.xml";
        constexpr const char* kNodeRefFile = "config/nodes/HudRef.xml";
        constexpr const char* kScreenFile = "config/Hud.ui.xml";
        constexpr const char* kDetailWindow = "files";
        constexpr StringView kTextText = "<InspectedTextConfig value=\"one\"/>\n";
        constexpr StringView kTypedText = "<root>\n    <sinks>\n        <sink type=\"ConsoleSink\" priority=\"1\"/>\n    </sinks>\n</root>\n";
        const ConfigTextAddress kValue{{}, "value", 0};

    }  // namespace

    /// The widget with the editor's own inspector types over a content root of its own, beside the Config Editor's model over a manager of the same
    /// root, in an ImGui context with no backend
    class ConfigAssetInspectorTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("configassetinspector");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / kTextFile, kTextText);
            WriteFile(_dir / kTypedFile, kTypedText);
            WriteFile(_dir / kSpriteFile, "<root value=\"one\"/>");
            WriteFile(_dir / kSceneFile, "<SceneManager value=\"one\"/>");
            WriteFile(_dir / kNodeRefFile, "<node value=\"one\" ref=\"nodes/Other\"/>");
            WriteFile(_dir / kScreenFile, "<screen value=\"one\"/>");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();
            _manager.Initialize();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _model = New<ConfigEditorPanelModel>();
            _model->Initialize();
            _model->UseConfigManager(&_manager);

            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetRegistry(_registry);
            _widget->SetControlService(_service);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void TearDown() override {
            _widget.Reset();
            _model.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            EditorUndoRegistry::GetInstance().FocusScene();
            RemoveDirectory(_dir);
        }

        /// A frame of the editor as far as the two see it: the detail of `_detail` as the Files panel draws it, then the asset windows
        void Frame(FunctionRef<void()> before) {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            before();
            if (!_detail.Empty()) {
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kDetailSize);
                if (ImGui::Begin(kDetailWindow)) {
                    _widget->DrawDetail(_detail, _detailKind);
                }
                ImGui::End();
            }
            _widget->Update();
            ImGui::Render();
        }

        void Frame() {
            Frame([] {});
        }

        void Settle(int frames = kSettleFrames) {
            for (int i = 0; i < frames; ++i) {
                Frame();
            }
        }

        /// Opens the asset and draws until its window stands
        AssetInspectorWindow& Open(StringView path) {
            const AssetOpenResult result = _widget->Open(path);
            EXPECT_NE(result.window, nullptr) << result.refusal.c_str();
            Settle();
            return Require(_widget->GetHost().Find(path));
        }

        AssetInspectorWindow* Window(StringView path) const {
            return _widget->GetHost().Find(path);
        }

        ConfigAssetInspector& Inspector(StringView path) {
            AssetInspectorWindow& window = Require(Window(path));
            EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(ConfigAssetInspector::kId).ToStringView());
            return *static_cast<ConfigAssetInspector*>(window.inspector.get());
        }

        ConfigDocumentStore& Store() {
            return _model->GetStore();
        }

        bool IsReportedDirty(PoolString config) {
            Vector<EditorDocumentState> documents;
            _model->AppendDocuments(documents);
            const String id = Format("config:{}", config.ToStringView());
            for (const EditorDocumentState& document : documents) {
                if (document.id == id) {
                    return document.dirty;
                }
            }
            return false;
        }

        /// The first visible item of the window of the asset @p path whose label holds @p part
        const ImGuiItemRecord* Find(StringView path, StringView part) {
            const AssetInspectorWindow* const window = Window(path);
            if (window == nullptr) {
                return nullptr;
            }
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.MatchesWindow(window->title) && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The first visible item of any window whose label holds @p part
        const ImGuiItemRecord* FindAnywhere(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        void ClickItem(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle(kPauseFrames);
        }

        void Click(StringView path, StringView part) {
            SCOPED_TRACE(String(part).c_str());
            ClickItem(Find(path, part));
        }

        /// Clicks into the text field of the window of @p path, types @p text after what it shows and confirms with Enter
        void Type(StringView path, const char* text) {
            Click(path, "##value");
            ImGuiIO& io = ImGui::GetIO();
            io.AddInputCharactersUTF8(text);
            Settle();
            io.AddKeyEvent(ImGuiKey_Enter, true);
            Frame();
            io.AddKeyEvent(ImGuiKey_Enter, false);
            Settle(kPauseFrames);
        }

        /// Draws the detail of @p file in every frame from now on
        void ShowDetail(const char* file, AssetKind kind) {
            _detail = PoolString::Intern(file);
            _detailKind = kind;
            Settle();
        }

        /// Clicks into the field of the section and types after what it shows, confirmed with Enter
        void TypeInSection(const char* text) {
            ClickItem(FindAnywhere("##value"));
            ImGuiIO& io = ImGui::GetIO();
            io.AddInputCharactersUTF8(text);
            Settle();
            io.AddKeyEvent(ImGuiKey_Enter, true);
            Frame();
            io.AddKeyEvent(ImGuiKey_Enter, false);
            Settle(kPauseFrames);
        }

        void Run(PoolString command) {
            EditorCommandEvent::Emit(command);
            Settle();
        }

        String Staged() {
            ConfigDocumentSession* const session = Store().Find(kText);
            const String* const value = session != nullptr ? session->GetStagedChanges().Get("InspectedTextConfig@value") : nullptr;
            return value != nullptr ? *value : String();
        }

        String OnDisk(StringView file) const {
            return ReadFile(_dir / file);
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        AssetInspectorRegistry _registry;
        ControlService _service;
        IntrusivePtr<ConfigEditorPanelModel> _model;
        IntrusivePtr<AssetInspectorWidget> _widget;
        PoolString _detail;  ///< empty: no detail is drawn
        AssetKind _detailKind = AssetKind::None;
    };

    TEST_F(ConfigAssetInspectorTest, TheWindowAndTheSelectedConfigAreOneSession) {
        Open(kTextFile);
        ASSERT_TRUE(Store().IsShown(kText));

        Type(kTextFile, "x");

        EXPECT_EQ(Staged(), "onex");
        EXPECT_TRUE(Inspector(kTextFile).HasUnsavedEdits());
        _model->SelectConfig(kText);
        EXPECT_TRUE(_model->HasUnsavedEdits());

        _model->StageText(kValue, "two");
        Settle();
        // What is typed goes after what the field shows
        Type(kTextFile, "y");

        EXPECT_EQ(Staged(), "twoy");
        const ConfigDocumentSession* const session = Store().Find(kText);
        ASSERT_NE(session, nullptr);
        EXPECT_EQ(session->GetHistory().GetStepCount(), 3u);
    }

    TEST_F(ConfigAssetInspectorTest, SaveWritesTheFileAndKeepsTheSteps) {
        Open(kTypedFile);
        Click(kTypedFile, "colorEnabled##");
        ASSERT_TRUE(Inspector(kTypedFile).HasUnsavedEdits());
        ASSERT_EQ(OnDisk(kTypedFile), kTypedText);

        Click(kTypedFile, "Save");

        EXPECT_NE(OnDisk(kTypedFile).find("colorEnabled=\"false\""), String::npos);
        EXPECT_FALSE(Inspector(kTypedFile).HasUnsavedEdits());
        EXPECT_EQ(Inspector(kTypedFile).GetHistory().GetStepCount(), 1u);
    }

    TEST_F(ConfigAssetInspectorTest, TheWindowIsTheUndoTargetAndClaimsTheSaveWhileItHasTheFocusAndShows) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        _model->SelectConfig(kText);
        _model->StageText(kValue, "two");
        registry.FocusScene();
        const AssetInspectorWindow& window = Open(kTypedFile);
        const ConfigAssetInspector& inspector = Inspector(kTypedFile);
        ASSERT_TRUE(registry.IsTarget(inspector));
        EXPECT_EQ(registry.GetTarget().GetDocumentName(), kTyped.ToStringView());
        Click(kTypedFile, "colorEnabled##");

        Run(EditorCommandIds::kEditUndo);
        EXPECT_FALSE(inspector.HasUnsavedEdits());
        Run(EditorCommandIds::kEditRedo);
        EXPECT_TRUE(inspector.HasUnsavedEdits());
        // The History panel steps the target by position
        EXPECT_EQ(registry.GetTarget().JumpTo(0), EditResult::Applied);
        EXPECT_EQ(registry.GetTarget().JumpTo(1), EditResult::Applied);

        EXPECT_FALSE(_model->RunCommand(PoolString(EditorCommandIds::kConfigSave).ToStringView(), "")) << "the window claims the chord";
        Run(EditorCommandIds::kConfigSave);
        EXPECT_NE(OnDisk(kTypedFile).find("colorEnabled=\"false\""), String::npos);
        EXPECT_EQ(OnDisk(kTextFile), kTextText) << "the selected config is not the one the person looks at";

        Frame([&window] { ImGui::SetWindowCollapsed(window.title.c_str(), true); });
        Settle();
        EXPECT_TRUE(registry.IsSceneTarget());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_FALSE(inspector.HasUnsavedEdits()) << "a hidden window takes no step";
        Frame([&window] { ImGui::SetWindowCollapsed(window.title.c_str(), false); });
        Settle();
        EXPECT_TRUE(registry.IsTarget(inspector));

        // Another target ends the claim
        registry.FocusScene();
        EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kConfigSave).ToStringView(), ""));
        EXPECT_NE(OnDisk(kTextFile).find("two"), String::npos);
    }

    TEST_F(ConfigAssetInspectorTest, AConfigEditedInTheDetailIsTheConfigEditorsSessionAndAnotherFileKeepsTheEdit) {
        constexpr const char* kFilesWindow = "files";
        const auto detail = [this](const char* file) {
            Frame([this, file] {
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kDetailSize);
                if (ImGui::Begin(kFilesWindow)) {
                    _widget->DrawDetail(PoolString::Intern(file), AssetKind::Config);
                }
                ImGui::End();
            });
        };
        const auto settle = [&detail](const char* file) {
            for (int i = 0; i < kSettleFrames; ++i) {
                detail(file);
            }
        };
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        registry.FocusScene();
        settle(kTypedFile);
        const ImGuiItemRecord* const box = FindAnywhere("colorEnabled##");
        ASSERT_NE(box, nullptr);
        const ImVec2 at(box->CenterX(), box->CenterY());
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(at.x, at.y);
        detail(kTypedFile);
        io.AddMouseButtonEvent(0, true);
        detail(kTypedFile);
        io.AddMouseButtonEvent(0, false);
        settle(kTypedFile);

        EXPECT_TRUE(IsReportedDirty(kTyped));
        EXPECT_FALSE(registry.IsSceneTarget());
        // Frames that draw no detail: a hidden one gives the target back and takes no step
        Settle();
        EXPECT_TRUE(registry.IsSceneTarget());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_TRUE(IsReportedDirty(kTyped));
        settle(kTypedFile);

        settle(kTextFile);

        EXPECT_TRUE(IsReportedDirty(kTyped));
        ASSERT_NE(Store().Find(kTyped), nullptr);
        EXPECT_EQ(Store().Find(kTyped)->GetHistory().GetStepCount(), 1u);
    }

    TEST_F(ConfigAssetInspectorTest, ADetailThatGoesLeavesTheSessionTheWindowStillShows) {
        const AssetInspectorWindow& window = Open(kTypedFile);
        Click(kTypedFile, "colorEnabled##");
        Click(kTypedFile, "Save");
        ASSERT_EQ(Inspector(kTypedFile).GetHistory().GetStepCount(), 1u);
        _widget->GetHost().ShowDetail(PoolString::Intern(kTypedFile), AssetKind::Config);
        _widget->GetHost().CloseDetail();
        // Collapsed, so the window does not mark the session anew before the detail's inspector dies
        Frame([&window] { ImGui::SetWindowCollapsed(window.title.c_str(), true); });
        Settle();

        EXPECT_TRUE(Store().IsShown(kTyped));
        EXPECT_EQ(Inspector(kTypedFile).GetHistory().GetStepCount(), 1u) << "a session that went would have lost its steps";
    }

    TEST_F(ConfigAssetInspectorTest, ClosingAWindowDropsNoEditAndAReopenShowsThemWithTheirSteps) {
        Open(kTypedFile);
        Click(kTypedFile, "colorEnabled##");
        const ImGuiWindow* const asset = ImGui::FindWindowByName(Require(Window(kTypedFile)).title.c_str());
        ASSERT_NE(asset, nullptr);
        const ImGuiID closeId = ImHashStr("#CLOSE", 0, asset->ID);
        const ImGuiItemRecord* close = nullptr;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.id == closeId) {
                close = &item;
            }
        }

        ClickItem(close);

        ASSERT_EQ(Window(kTypedFile), nullptr);
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget());
        EXPECT_FALSE(Store().IsShown(kTyped));
        EXPECT_TRUE(IsReportedDirty(kTyped));

        Open(kTypedFile);

        EXPECT_TRUE(Inspector(kTypedFile).HasUnsavedEdits());
        EXPECT_EQ(Inspector(kTypedFile).GetHistory().GetStepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_FALSE(Inspector(kTypedFile).HasUnsavedEdits()) << "the step of the first window";
        Run(EditorCommandIds::kEditRedo);

        // A clean one leaves nothing behind
        Open(kTextFile);
        AssetInspectorHost::Close(Require(Window(kTextFile)));
        Settle();
        EXPECT_EQ(Store().Find(kText), nullptr);
    }

    TEST_F(ConfigAssetInspectorTest, ReloadAsksFirstWhenThereAreUnsavedEdits) {
        Open(kTextFile);
        Type(kTextFile, "x");
        WriteFile(_dir / kTextFile, "<InspectedTextConfig value=\"by hand\"/>\n");

        Click(kTextFile, "Reload");
        ASSERT_NE(FindAnywhere("Discard & Reload"), nullptr);
        ClickItem(FindAnywhere("Cancel"));
        EXPECT_EQ(FindAnywhere("Discard & Reload"), nullptr);
        EXPECT_EQ(Staged(), "onex");

        Click(kTextFile, "Reload");
        ClickItem(FindAnywhere("Discard & Reload"));

        EXPECT_FALSE(Inspector(kTextFile).HasUnsavedEdits());
        EXPECT_STREQ(_manager.GetConfig(kText).GetPugiNode().attribute("value").as_string(), "by hand");

        // With nothing to lose it reads at once
        WriteFile(_dir / kTextFile, "<InspectedTextConfig value=\"again\"/>\n");
        Click(kTextFile, "Reload");
        EXPECT_EQ(FindAnywhere("Discard & Reload"), nullptr);
        EXPECT_STREQ(_manager.GetConfig(kText).GetPugiNode().attribute("value").as_string(), "again");
    }

    TEST_F(ConfigAssetInspectorTest, AChangeOnDiskDropsTheEditsAndTheSessionKeepsItsNotice) {
        Open(kTextFile);
        Type(kTextFile, "x");
        WriteFile(_dir / kTextFile, "<InspectedTextConfig value=\"by hand\"/>\n");

        // What the hot reload of the config manager does
        ASSERT_TRUE(_manager.ReloadConfig(kText));
        Settle();

        EXPECT_FALSE(Inspector(kTextFile).HasUnsavedEdits());
        _model->SelectConfig(kText);
        _model->SelectConfig(kTyped);
        const ConfigDocumentSession* const session = Store().Find(kText);
        ASSERT_NE(session, nullptr);
        EXPECT_TRUE(session->ShowsChangedOnDiskNotice());
        Type(kTextFile, "y");
        EXPECT_EQ(Staged(), "by handy") << "the field shows the file";
    }

    TEST_F(ConfigAssetInspectorTest, ADeletedFileWithUnsavedEditsKeepsItsWindowAndSaveWritesItAgain) {
        Open(kTextFile);
        Type(kTextFile, "x");
        RemoveFileIfPresent(_dir / kTextFile);

        Run(EditorCommandIds::kAssetBrowserRescan);

        ASSERT_NE(Window(kTextFile), nullptr);
        EXPECT_TRUE(Window(kTextFile)->missing);
        EXPECT_EQ(_widget->Open(kTextFile).outcome, AssetOpenOutcome::Raised);

        Click(kTextFile, "Save");

        EXPECT_NE(OnDisk(kTextFile).find("onex"), String::npos);
        ASSERT_NE(Window(kTextFile), nullptr);
        EXPECT_FALSE(Window(kTextFile)->missing);
    }

    TEST_F(ConfigAssetInspectorTest, DiscardingTheEditsOfADeletedFileClosesItsWindow) {
        Open(kTextFile);
        Type(kTextFile, "x");
        RemoveFileIfPresent(_dir / kTextFile);
        Run(EditorCommandIds::kAssetBrowserRescan);

        Click(kTextFile, "Reload");
        ClickItem(FindAnywhere("Discard & Reload"));

        EXPECT_EQ(Window(kTextFile), nullptr);
    }

    TEST_F(ConfigAssetInspectorTest, TheSpriteLibraryAndAFileThatIsNotTheLoadedConfigTakeNoEdit) {
        WriteFile(_dir / kLateFile, "<LateConfig value=\"one\"/>\n");
        EditorUndoRegistry::GetInstance().FocusScene();

        Open(kSpriteFile);
        EXPECT_NE(Inspector(kSpriteFile).GetRefusal().find("under the file in Files"), StringView::npos);
        EXPECT_EQ(Find(kSpriteFile, "Save"), nullptr);
        EXPECT_FALSE(Inspector(kSpriteFile).HasUnsavedEdits());
        Open(kLateFile);
        EXPECT_NE(Inspector(kLateFile).GetRefusal().find("not the loaded config"), StringView::npos);
        EXPECT_EQ(Find(kLateFile, "Save"), nullptr);
        EXPECT_EQ(Find(kLateFile, "##value"), nullptr);
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget()) << "a window with nothing to step leaves the target";
    }

    TEST_F(ConfigAssetInspectorTest, WithNoConfigEditorWidgetTheWindowTakesNoEdit) {
        Open(kTextFile);
        ASSERT_NE(Find(kTextFile, "##value"), nullptr);

        _model.Reset();
        Settle();

        EXPECT_NE(Inspector(kTextFile).GetRefusal().find("no ConfigEditorPanel widget"), StringView::npos);
        EXPECT_EQ(Find(kTextFile, "Save"), nullptr);
        EXPECT_EQ(Find(kTextFile, "##value"), nullptr);
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget());
    }

    TEST_F(ConfigAssetInspectorTest, AFocusedWindowOpenedBeforeTheStoreBecomesTheTargetWhenTheStoreAppears) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        _model.Reset();
        registry.FocusScene();
        Open(kTypedFile);
        ASSERT_FALSE(Inspector(kTypedFile).TakesConfig());

        _model = New<ConfigEditorPanelModel>();
        _model->Initialize();
        _model->UseConfigManager(&_manager);
        Settle();

        ASSERT_TRUE(registry.IsTarget(Inspector(kTypedFile)));
        EXPECT_FALSE(_model->RunCommand(PoolString(EditorCommandIds::kConfigSave).ToStringView(), "")) << "the window claims the chord";
    }

    TEST_F(ConfigAssetInspectorTest, TheSceneFileANodeRefFileAndTheLibraryAreEditedInTheSectionAsConfig) {
        const Array<Pair<const char*, AssetKind>, 3> files = {Pair<const char*, AssetKind>{kSceneFile, AssetKind::Scene}, {kNodeRefFile, AssetKind::Node}, {kSpriteFile, AssetKind::Config}};
        for (const auto& [file, kind] : files) {
            SCOPED_TRACE(file);
            const PoolString config = PoolString::Intern(PathStem(file));
            const String before = OnDisk(file);
            ShowDetail(file, kind);
            ASSERT_EQ(Store().Find(config), nullptr) << "a closed section holds no session";

            ClickItem(FindAnywhere("As config"));
            ASSERT_NE(Store().Find(config), nullptr);
            EXPECT_FALSE(EditorUndoRegistry::GetInstance().IsSceneTarget());
            TypeInSection("x");
            EXPECT_TRUE(IsReportedDirty(config));
            Run(EditorCommandIds::kEditUndo);
            EXPECT_FALSE(IsReportedDirty(config));
            Run(EditorCommandIds::kEditRedo);
            Run(EditorCommandIds::kConfigSave);

            EXPECT_FALSE(IsReportedDirty(config));
            EXPECT_NE(OnDisk(file), before);
            EXPECT_NE(OnDisk(file).find("\"onex\""), String::npos) << OnDisk(file).c_str();

            ClickItem(FindAnywhere("As config"));
            EXPECT_EQ(Store().Find(config), nullptr) << "a closed section holds no session";
            EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget());
        }
    }

    TEST_F(ConfigAssetInspectorTest, AClosedSectionGivesTheFocusBackToTheInspectorAboveAndKeepsNoUnsavedEdit) {
        InspectorProbes probes;
        _registry.RegisterSuffix("probe"_intern, ".ui.xml", probes.Factory());
        ShowDetail(kScreenFile, AssetKind::UiDocument);
        ClickItem(FindAnywhere("As config"));
        ProbeInspector* const probe = probes.Find(kScreenFile);
        ASSERT_NE(probe, nullptr);
        TypeInSection("x");
        const int focuses = probe->focuses;
        const PoolString config = "Hud.ui"_intern;

        ClickItem(FindAnywhere("As config"));

        EXPECT_EQ(probe->focuses, focuses + 1);
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget()) << "the probe takes no target of its own";
        EXPECT_TRUE(IsReportedDirty(config)) << "closing drops no edit";
        const ConfigDocumentSession* const session = Store().Find(config);
        ASSERT_NE(session, nullptr);
        EXPECT_FALSE(Store().IsShown(config));
        // The probes of this case die before the fixture's widget would
        _widget.Reset();
    }

    TEST_F(ConfigAssetInspectorTest, TheListOfTheWindowsSaysWhichHasUnsavedEdits) {
        Open(kTextFile);
        Type(kTextFile, "x");

        const ControlReply reply = CallControlText(_service, 1, "asset_inspectors");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(reply.Result().Raw(), R"({"inspectors":[{"dirty":true,"inspector":"configInspector","kind":"Config","path":"config/InspectedTextConfig.xml",)"
                                        R"("window":"InspectedTextConfig.xml###AssetInspector/config/InspectedTextConfig.xml"}]})");
    }

    TEST_F(ConfigAssetInspectorTest, SteadyFramesWithEditedWindowsBesideTheDetailAllocateNothing) {
        Open(kTypedFile);
        Click(kTypedFile, "colorEnabled##");
        Open(kTextFile);
        Type(kTextFile, "x");
        ShowDetail(kTypedFile, AssetKind::Config);
        Settle(kPauseFrames);

        ExpectNoAllocations([&] { Settle(kSteadyFrames); });
    }

}  // namespace BECore::Tests
