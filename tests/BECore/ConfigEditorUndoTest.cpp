// Undo and redo of the Config Editor's model (Widgets/ConfigEditor), in both modes, with the unsaved mark and what clears the steps.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Logger/ConsoleSink.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/ConfigEditor/ConfigSessionView.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        const PoolString kTextConfig = "UndoTextConfig"_intern;
        const PoolString kTypedConfig = "LoggerConfig"_intern;
        constexpr StringView kTextText = "<UndoTextConfig value=\"one\">\n    <item name=\"a\">first<b/>second</item>\n</UndoTextConfig>\n";
        constexpr StringView kTypedText = "<root>\n    <sinks>\n        <sink type=\"ConsoleSink\" priority=\"1\"/>\n    </sinks>\n</root>\n";
        constexpr StringView kValueKey = "UndoTextConfig@value";
        constexpr int kSteadyFrames = 20;
        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kViewSize{600.0f, 800.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kPauseFrames = 30;  // longer than ImGui's double click time
        constexpr int kDragSteps = 4;
        constexpr float kDragStepPixels = 20.0f;
        constexpr const char* kLeftWindow = "left";
        constexpr const char* kRightWindow = "right";

        const ConfigTextAddress kValue{{}, "value", 0};
        const ConfigTextAddress kSecondText{{0}, {}, 1};

    }  // namespace

    /// The model over a manager of its own on a `config` folder in a temporary directory
    class ConfigEditorUndoTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("cfg_editor_undo");
            MakeEmptyDirectory(_dir);
            WriteFile(TextFile(), kTextText);
            WriteFile(TypedFile(), kTypedText);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();

            _model = New<ConfigEditorPanelModel>();
            _model->Initialize();
            _model->UseConfigManager(&_manager);
            _model->Update();
        }

        void TearDown() override {
            _model.Reset();
            RemoveDirectory(_dir);
        }

        Path TextFile() const {
            return _dir / "UndoTextConfig.xml";
        }

        Path TypedFile() const {
            return _dir / "LoggerConfig.xml";
        }

        /// A directory where the file was: nothing can be written there
        static void BlockFile(const Path& file) {
            RemoveFileIfPresent(file);
            MakeEmptyDirectory(file);
        }

        void Select(PoolString name) {
            ASSERT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kConfigEditorSelect).ToStringView(), name.ToStringView()));
        }

        void Run(PoolString command) {
            ASSERT_TRUE(_model->RunCommand(command.ToStringView(), ""));
        }

        void Stage(const ConfigTextAddress& address, StringView value) {
            _model->StageText(address, value);
            _model->Update();
        }

        /// The staged value of the attribute `value`, empty when none is
        String Staged() const {
            const String* value = _model->GetStagedChanges().Get(kValueKey);
            return value != nullptr ? *value : String();
        }

        ReflectedConfigDocument& Document() {
            ReflectedConfigDocument* document = _model->GetDocument();
            EXPECT_NE(document, nullptr);
            return *document;
        }

        const ReflectedConfigDocument::Element& Element() {
            return Document().GetLists().front().elements.front();
        }

        ConsoleSink& Sink() {
            return *static_cast<ConsoleSink*>(Element().object.Get());
        }

        /// What an edit in the panel does: the object changes and the document is told
        void SetSinkPriority(int priority) {
            Sink().SetPriority(priority);
            Document().NoteChange();
            _model->Update();
        }

        /// The flag the Save button shows and the one `editor_state` reports, which must agree
        bool IsUnsaved() {
            Vector<EditorDocumentState> documents;
            _model->AppendDocuments(documents);
            const bool reported = documents.size() == 1 && documents.front().dirty;
            EXPECT_EQ(_model->GetView().hasStaged, reported);
            EXPECT_EQ(_model->HasUnsavedEdits(), reported);
            return reported;
        }

        size_t Steps() const {
            return _model->GetHistory().GetStepCount();
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        IntrusivePtr<ConfigEditorPanelModel> _model;
    };

    TEST_F(ConfigEditorUndoTest, ConfirmedTextValuesAreStepsThatAreTakenBackAndRepeated) {
        Select(kTextConfig);

        Stage(kValue, "two");
        Stage(kValue, "two");
        Stage(kSecondText, "words");
        ASSERT_EQ(Steps(), 2u) << "a value the field shows already is no step";
        EXPECT_TRUE(IsUnsaved());

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_EQ(_model->Undo(), EditResult::NothingToDo);
        EXPECT_TRUE(_model->GetStagedChanges().IsEmpty()) << "the values of the file are not staged";
        EXPECT_FALSE(IsUnsaved());

        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_EQ(Staged(), "two");
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->JumpTo(2), EditResult::Applied);
        Run(EditorCommandIds::kConfigSave);
        const String saved = ReadFile(TextFile());
        EXPECT_NE(saved.find("value=\"two\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(">first<b />words<"), String::npos) << saved.c_str();
    }

    TEST_F(ConfigEditorUndoTest, ATextValueTypedBackIsAStepThatLeavesTheConfigSaved) {
        Select(kTextConfig);

        Stage(kValue, "two");
        Stage(kValue, "one");

        EXPECT_EQ(Steps(), 2u);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_EQ(Staged(), "two");
        EXPECT_TRUE(IsUnsaved());
    }

    TEST_F(ConfigEditorUndoTest, EditsOfObjectsAreTakenBackAndTheHeadersAndTheFlagFollow) {
        Select(kTypedConfig);
        SetSinkPriority(4);
        Document().SetEnabled(0, 0, false);
        ASSERT_TRUE(Document().ChangeType(0, 0, Require(TypeRegistry::GetInstance().Find("OutputSink"))).has_value());
        _model->Update();
        ASSERT_EQ(Steps(), 3u);

        EXPECT_EQ(_model->JumpTo(0), EditResult::Applied);
        EXPECT_EQ(Element().type->Name(), "ConsoleSink");
        EXPECT_TRUE(Element().enabled);
        EXPECT_EQ(Sink().GetPriority(), 1);
        EXPECT_FALSE(IsUnsaved());

        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_EQ(Sink().GetPriority(), 4);
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->JumpTo(3), EditResult::Applied);
        EXPECT_EQ(Element().type->Name(), "OutputSink");
        EXPECT_FALSE(Element().enabled);
    }

    TEST_F(ConfigEditorUndoTest, ASaveKeepsTheStepsAndAnUndoAfterItIsUnsaved) {
        Select(kTypedConfig);
        SetSinkPriority(4);
        Run(EditorCommandIds::kConfigSave);
        ASSERT_EQ(Steps(), 1u);
        EXPECT_FALSE(IsUnsaved());
        SetSinkPriority(5);
        ASSERT_EQ(Steps(), 2u) << "an edit does not join the saved step";

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        Run(EditorCommandIds::kConfigSave);

        EXPECT_NE(ReadFile(TypedFile()).find("priority=\"1\""), String::npos);
        EXPECT_FALSE(IsUnsaved());
    }

    TEST_F(ConfigEditorUndoTest, ASavedTextEditIsTakenBackTheSameWay) {
        Select(kTextConfig);
        Stage(kValue, "two");
        Run(EditorCommandIds::kConfigSave);
        ASSERT_EQ(Steps(), 1u);
        EXPECT_FALSE(IsUnsaved());

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_EQ(Staged(), "one");
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        Run(EditorCommandIds::kConfigSave);

        EXPECT_NE(ReadFile(TextFile()).find("value=\"one\""), String::npos);
        EXPECT_FALSE(IsUnsaved());
    }

    TEST_F(ConfigEditorUndoTest, AFailedSaveLeavesObjectsUnsavedThroughUndoAndRedo) {
        Select(kTypedConfig);
        SetSinkPriority(4);
        BlockFile(TypedFile());
        Run(EditorCommandIds::kConfigSave);

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_TRUE(IsUnsaved()) << "the file does not hold what the XML does";

        RemoveDirectory(TypedFile());
        Run(EditorCommandIds::kConfigSave);
        EXPECT_FALSE(IsUnsaved());
    }

    TEST_F(ConfigEditorUndoTest, AFailedSaveLeavesTextUnsavedThroughUndoAndRedo) {
        Select(kTextConfig);
        Stage(kValue, "two");
        BlockFile(TextFile());
        Run(EditorCommandIds::kConfigSave);

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_TRUE(_model->GetStagedChanges().IsEmpty()) << "the XML holds the value";
        EXPECT_TRUE(IsUnsaved());

        RemoveDirectory(TextFile());
        Run(EditorCommandIds::kConfigSave);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_NE(ReadFile(TextFile()).find("value=\"two\""), String::npos);
    }

    TEST_F(ConfigEditorUndoTest, ASwitchAReloadAndAChangeOnDiskLeaveNoStep) {
        Select(kTextConfig);
        Stage(kValue, "two");
        Run(EditorCommandIds::kConfigSave);
        Select(kTypedConfig);
        EXPECT_EQ(Steps(), 0u) << "a switch, of a saved config too";

        SetSinkPriority(4);
        Run(EditorCommandIds::kConfigEditorReload);
        Run(EditorCommandIds::kConfigEditorReloadDiscard);
        EXPECT_EQ(Steps(), 0u);

        SetSinkPriority(4);
        String changed(kTypedText);
        changed.replace(changed.find("priority=\"1\""), StringView("priority=\"1\"").size(), "priority=\"9\"");
        WriteFile(TypedFile(), changed);
        ASSERT_TRUE(_manager.ReloadConfig(kTypedConfig));
        EXPECT_EQ(Steps(), 0u);
        EXPECT_EQ(_model->Undo(), EditResult::NothingToDo);
        EXPECT_EQ(Sink().GetPriority(), 9);
    }

    TEST_F(ConfigEditorUndoTest, ASaveThatMakesATextConfigOpenAsObjectsDropsItsSteps) {
        WriteFile(TypedFile(), "<root>\n    <sinks>\n        <sink type=\"NoSuchSink\"/>\n    </sinks>\n</root>\n");
        ASSERT_TRUE(_manager.ReloadConfig(kTypedConfig));
        Select(kTypedConfig);
        ASSERT_EQ(_model->GetDocument(), nullptr);
        Stage({{0, 0}, "type", 0}, "ConsoleSink");
        ASSERT_EQ(Steps(), 1u);

        Run(EditorCommandIds::kConfigSave);

        EXPECT_NE(_model->GetDocument(), nullptr);
        EXPECT_EQ(Steps(), 0u);
        EXPECT_FALSE(IsUnsaved());
        SetSinkPriority(4);
        EXPECT_EQ(Steps(), 1u) << "the objects record into the same history";
    }

    TEST_F(ConfigEditorUndoTest, TheUndoCommandsStepTheConfigOnlyWhileItIsTheUndoTarget) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        const auto runs = [&](PoolString command) { return _model->RunCommand(command.ToStringView(), ""); };
        Select(kTypedConfig);
        SetSinkPriority(4);
        registry.FocusScene();
        EXPECT_FALSE(runs(EditorCommandIds::kEditUndo));
        EXPECT_EQ(Sink().GetPriority(), 4);

        _model->OnFocusGained();
        ASSERT_TRUE(registry.IsTarget(*_model));
        EXPECT_EQ(registry.GetTarget().GetDocumentName(), kTypedConfig.ToStringView());
        const uint64_t sceneSteps = CoreManager::GetSceneEditHistory().Version();
        EXPECT_TRUE(runs(EditorCommandIds::kEditUndo));
        EXPECT_EQ(Sink().GetPriority(), 1);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_TRUE(runs(EditorCommandIds::kEditRedo));
        EXPECT_EQ(Sink().GetPriority(), 4);
        EXPECT_EQ(CoreManager::GetSceneEditHistory().Version(), sceneSteps);

        registry.FocusScene();
        EXPECT_FALSE(runs(EditorCommandIds::kEditUndo));
        EXPECT_EQ(Sink().GetPriority(), 4);
    }

    TEST_F(ConfigEditorUndoTest, AClosedPanelAndAModelThatDiesGiveTheUndoTargetBackToTheScene) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        _model->OnFocusGained();
        const uint64_t revision = registry.Revision();
        _model->OnFocusGained();
        EXPECT_EQ(registry.Revision(), revision) << "the target did not change";

        _model->OnOpenChanged(false);
        EXPECT_TRUE(registry.IsSceneTarget());
        EXPECT_NE(registry.Revision(), revision);

        _model->OnFocusGained();
        ASSERT_FALSE(registry.IsSceneTarget());
        _model.Reset();
        EXPECT_TRUE(registry.IsSceneTarget());
    }

    TEST_F(ConfigEditorUndoTest, ASteadyUpdateWithStepsAllocatesNothing) {
        Select(kTypedConfig);
        SetSinkPriority(4);
        ASSERT_EQ(_model->Undo(), EditResult::Applied);

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                _model->Update();
            }
        });
    }

    /// Two views of the session the model selected, in two windows of an ImGui context with no backend
    class ConfigSessionViewTest : public ConfigEditorUndoTest {
    protected:
        void SetUp() override {
            ConfigEditorUndoTest::SetUp();
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());
        }

        void TearDown() override {
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            ConfigEditorUndoTest::TearDown();
        }

        void DrawView(const char* window, float x, ConfigSessionView& view) {
            ImGui::SetNextWindowPos(ImVec2(x, 0.0f));
            ImGui::SetNextWindowSize(kViewSize);
            ConfigDocumentSession* const session = _model->GetStore().GetSelected();
            // A window that appears would take the focus, and with it the item a drag holds
            if (ImGui::Begin(window, nullptr, ImGuiWindowFlags_NoFocusOnAppearing) && session != nullptr) {
                view.Draw(*session);
            }
            ImGui::End();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            DrawView(kLeftWindow, 0.0f, _left);
            if (_showRight) {
                DrawView(kRightWindow, kViewSize.x + 20.0f, _right);
            }
            ImGui::Render();
        }

        void Frames(int count) {
            for (int i = 0; i < count; ++i) {
                Frame();
            }
        }

        /// The first visible item of @p window whose label holds @p part
        const ImGuiItemRecord* Find(const char* window, StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.MatchesWindow(window) && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        void Press(ImVec2 point) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
        }

        void Release() {
            ImGui::GetIO().AddMouseButtonEvent(0, false);
            Frames(kPauseFrames);
        }

        void MoveRight(ImVec2 start, int from, int to) {
            for (int step = from; step <= to; ++step) {
                ImGui::GetIO().AddMousePosEvent(start.x + kDragStepPixels * static_cast<float>(step), start.y);
                Frame();
            }
        }

        static ImVec2 CenterOf(const ImGuiItemRecord* item) {
            EXPECT_NE(item, nullptr);
            return item != nullptr ? ImVec2(item->CenterX(), item->CenterY()) : ImVec2();
        }

        /// The number field of the sink's priority: ImGui draws it right before the name that drags it
        ImVec2 PriorityIn(const char* window) {
            const ImGuiItemRecord* label = Find(window, "priority##label_");
            return CenterOf(label != nullptr ? label - 1 : nullptr);
        }

        void DragPriority(const char* window) {
            const ImVec2 start = PriorityIn(window);
            Press(start);
            MoveRight(start, 1, kDragSteps);
            Release();
        }

        /// Clicks into the first text field of @p window, types @p text after what it shows and confirms with Enter
        void TypeInto(const char* window, const char* text) {
            Press(CenterOf(Find(window, "##value")));
            Release();
            ImGuiIO& io = ImGui::GetIO();
            io.AddInputCharactersUTF8(text);
            Frames(kSettleFrames);
            io.AddKeyEvent(ImGuiKey_Enter, true);
            Frame();
            io.AddKeyEvent(ImGuiKey_Enter, false);
            Frames(kPauseFrames);
        }

        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        ConfigSessionView _left;
        ConfigSessionView _right;
        bool _showRight = true;
    };

    TEST_F(ConfigSessionViewTest, ATextStagedOrTakenBackThroughOneViewShowsInTheOther) {
        Select(kTextConfig);
        Frames(kSettleFrames);

        TypeInto(kLeftWindow, "x");
        ASSERT_EQ(Staged(), "onex");
        // What is typed goes after what the field shows
        TypeInto(kRightWindow, "y");
        ASSERT_EQ(Staged(), "onexy");
        EXPECT_EQ(Steps(), 2u);

        ASSERT_EQ(_model->JumpTo(0), EditResult::Applied);
        Frames(kSettleFrames);
        TypeInto(kLeftWindow, "z");

        EXPECT_EQ(Staged(), "onez");
    }

    TEST_F(ConfigSessionViewTest, AnEditThroughTheSessionAfterAViewDrewItShowsInEveryView) {
        Select(kTypedConfig);
        Frames(kSettleFrames);
        ASSERT_NE(Find(kRightWindow, "sinks[0]: ConsoleSink"), nullptr);

        ASSERT_TRUE(Document().ChangeType(0, 0, Require(TypeRegistry::GetInstance().Find("OutputSink"))).has_value());
        Frames(kSettleFrames);

        EXPECT_NE(Find(kLeftWindow, "sinks[0]: OutputSink"), nullptr);
        EXPECT_NE(Find(kRightWindow, "sinks[0]: OutputSink"), nullptr);

        ASSERT_EQ(_model->Undo(), EditResult::Applied);
        Frames(kSettleFrames);

        EXPECT_NE(Find(kLeftWindow, "sinks[0]: ConsoleSink"), nullptr);
        EXPECT_NE(Find(kRightWindow, "sinks[0]: ConsoleSink"), nullptr);
    }

    TEST_F(ConfigSessionViewTest, AGestureInOneOfTwoViewsIsOneStep) {
        Select(kTypedConfig);
        Frames(kSettleFrames);

        DragPriority(kLeftWindow);
        EXPECT_EQ(Steps(), 1u);
        DragPriority(kRightWindow);
        EXPECT_EQ(Steps(), 2u);
        DragPriority(kLeftWindow);
        EXPECT_EQ(Steps(), 3u);
        EXPECT_GT(Sink().GetPriority(), 1);
    }

    TEST_F(ConfigSessionViewTest, AViewThatComesBackInTheMiddleOfAGestureDoesNotCutItInTwo) {
        Select(kTypedConfig);
        Frames(kSettleFrames);
        // The right view leaves while it knows of another item being active
        Press(CenterOf(Find(kLeftWindow, "colorEnabled##")));
        Frame();
        _showRight = false;
        Frame();
        Release();
        ASSERT_EQ(Steps(), 1u);

        const ImVec2 start = PriorityIn(kLeftWindow);
        Press(start);
        MoveRight(start, 1, kDragSteps);
        const int midway = Sink().GetPriority();
        _showRight = true;
        MoveRight(start, kDragSteps + 1, 2 * kDragSteps);
        ASSERT_GT(Sink().GetPriority(), midway) << "the drag goes on";
        Release();

        EXPECT_EQ(Steps(), 2u);
    }

}  // namespace BECore::Tests
