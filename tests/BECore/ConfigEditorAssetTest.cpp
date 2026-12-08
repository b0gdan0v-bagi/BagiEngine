#include <BECore/Config/ConfigManager.h>
#include <BECore/ConfigEditorTestModel.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Logger/ConsoleSink.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/ConfigEditorTestModel.gen.hpp>
#include <Widgets/ConfigEditor/ReflectedConfigDocument.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kPauseFrames = 30;  // longer than ImGui's double click time
        constexpr int kDragSteps = 4;
        constexpr float kDragStepPixels = 20.0f;
        constexpr StringView kPanelConfigName = "ConfigEditorPanel";
        constexpr StringView kShippedModel = "model=\"ConfigEditorPanelModel\"";
        constexpr StringView kTestModel = "model=\"ConfigEditorTestModel\"";
        const PoolString kAlpha = "AlphaConfig"_intern;
        const PoolString kBeta = "BetaConfig"_intern;
        constexpr StringView kAlphaText = "<AlphaConfig value=\"one\"/>\n";
        constexpr StringView kBetaText = "<BetaConfig value=\"other\"/>\n";
        /// A config with a registered reflected type, so it is drawn as objects
        constexpr StringView kTypedText = "<root>\n    <sinks>\n        <sink type=\"ConsoleSink\" priority=\"1\"/>\n    </sinks>\n</root>\n";

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ConfigEditorPanel.xml";
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    /// The shipped `ConfigEditorPanel.xml` hosted by a real `AssetPanelWidget` in an ImGui context with no backend, on a config folder of its own,
    /// found and driven the way a control client does it: by the labels of `ImGuiItemIndex`, with the mouse and the keyboard of ImGui
    class ConfigEditorAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("cfg_editor_asset");
            MakeEmptyDirectory(_dir);
            String asset = ReadFile(ShippedAssetFile());
            const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
            ASSERT_NE(at, String::npos);
            asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
            WriteFile(_dir / "ConfigEditorPanel.xml", asset);
            WriteFile(_dir / "AlphaConfig.xml", kAlphaText);
            WriteFile(_dir / "BetaConfig.xml", kBetaText);
            WriteFile(_dir / "LoggerConfig.xml", kTypedText);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            ConfigEditorTestModel::manager = &_manager;

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kPanelConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            Settle();
        }

        void TearDown() override {
            _widget.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            ConfigEditorTestModel::manager = nullptr;
            RemoveDirectory(_dir);
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The first visible item whose label holds @p part
        const ImGuiItemRecord* Find(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && Contains(item.label, part)) {
                    return &item;
                }
            }
            return nullptr;
        }

        void ClickAt(ImVec2 point) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        /// A click on the centre of the item, which must be there
        void Click(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            ClickAt(ImVec2(item->CenterX(), item->CenterY()));
        }

        /// The @p n-th visible item whose label holds @p part, in the order they were drawn
        const ImGuiItemRecord* FindNth(StringView part, size_t n) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && Contains(item.label, part) && n-- == 0) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// A click on the item drawn right after the first one whose label holds @p part: ImGui reports a combo with no label
        void ClickNextTo(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            const size_t next = static_cast<size_t>(item - _index.Items().data()) + 1;
            ASSERT_LT(next, _index.Items().size());
            const ImGuiItemRecord& record = _index.Items()[next];
            ClickAt(ImVec2(record.minX + record.maxY - record.minY, record.CenterY()));
        }

        /// Clicks into the input and types @p text at the end of what it holds; the field stays active
        void TypeInto(const ImGuiItemRecord* input, const char* text) {
            ASSERT_NE(input, nullptr);
            ClickAt(ImVec2(input->CenterX(), input->CenterY()));
            PressKey(ImGuiKey_End);
            ImGui::GetIO().AddInputCharactersUTF8(text);
            Settle();
        }

        void PressKey(ImGuiKey key) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(key, true);
            Frame();
            io.AddKeyEvent(key, false);
            Settle();
        }

        /// `TypeInto`, confirmed with Enter
        void EditInput(const ImGuiItemRecord* input, const char* text) {
            ASSERT_NO_FATAL_FAILURE(TypeInto(input, text));
            PressKey(ImGuiKey_Enter);
        }

        /// A click outside every window, which takes the focus from the active field
        void ClickOutside() {
            ClickAt(ImVec2(kDisplaySize.x - 1.0f, kDisplaySize.y - 1.0f));
        }

        /// The staged text of @p key, empty when nothing is staged for it
        static String Staged(StringView key) {
            const String* value = Model().GetStagedChanges().Get(key);
            return value != nullptr ? *value : String();
        }

        /// The row of `editor_state` the Config Editor reports for @p config, or null with no such row
        static Optional<EditorDocumentState> Document(StringView config) {
            const String id = Format("config:{}", config);
            for (EditorDocumentState& row : CoreManager::GetEditorDocuments().Collect()) {
                if (row.id == id) {
                    return std::move(row);
                }
            }
            return std::nullopt;
        }

        /// Frames enough that a click after them is no double click
        void Pause() {
            for (int i = 0; i < kPauseFrames; ++i) {
                Frame();
            }
        }

        /// The number field of @p name: ImGui draws it right before the name that drags it
        const ImGuiItemRecord* FindNumber(StringView name) {
            const ImGuiItemRecord* label = Find(Format("{}##label_", name));
            return label != nullptr && label != _index.Items().data() ? label - 1 : nullptr;
        }

        /// Presses the left button on the item, moves it to the right over a few frames and releases it
        void DragRight(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            const ImVec2 start(item->CenterX(), item->CenterY());
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(start.x, start.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            for (int step = 1; step <= kDragSteps; ++step) {
                io.AddMousePosEvent(start.x + kDragStepPixels * static_cast<float>(step), start.y);
                Frame();
            }
            io.AddMouseButtonEvent(0, false);
            Settle();
            Pause();
        }

        /// The model of the hosted asset
        static ConfigEditorTestModel& Model() {
            EXPECT_NE(ConfigEditorTestModel::live, nullptr);
            return *ConfigEditorTestModel::live;
        }

        /// The one sink of the open document
        static ConsoleSink& Sink() {
            ReflectedConfigDocument* document = Model().GetDocument();
            EXPECT_NE(document, nullptr);
            return *static_cast<ConsoleSink*>(document->GetLists().front().elements.front().object.Get());
        }

        static bool IsDirty(StringView config) {
            const Optional<EditorDocumentState> row = Document(config);
            return row.has_value() && row->dirty;
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(ConfigEditorAssetTest, TheWindowIsTheNamedOneAndWithNoSelectionHoldsTheListOnly) {
        EXPECT_NE(ImGui::FindWindowByName("Config Editor###ConfigEditor"), nullptr);
        EXPECT_NE(Find("AlphaConfig##"), nullptr);
        EXPECT_NE(Find("BetaConfig##"), nullptr);
        EXPECT_EQ(Find("Save"), nullptr);
        EXPECT_EQ(Find("Reload"), nullptr);
        EXPECT_EQ(Find("##value"), nullptr);
        EXPECT_FALSE(Document("AlphaConfig").has_value());
    }

    TEST_F(ConfigEditorAssetTest, AClickOnARowSelectsItAndShowsTheButtonsAndTheTree) {
        ASSERT_NO_FATAL_FAILURE(Click("AlphaConfig##"));

        EXPECT_NE(Find("Save"), nullptr);
        EXPECT_NE(Find("Reload"), nullptr);
        EXPECT_NE(Find("##value"), nullptr);
        const Optional<EditorDocumentState> row = Document("AlphaConfig");
        ASSERT_TRUE(row.has_value());
        EXPECT_FALSE(row->dirty);
    }

    TEST_F(ConfigEditorAssetTest, AnEditInTheTreeIsStagedAndSaveWritesTheFile) {
        ASSERT_NO_FATAL_FAILURE(Click("AlphaConfig##"));

        ASSERT_NO_FATAL_FAILURE(EditInput(Find("##value"), "x"));

        EXPECT_TRUE(IsDirty("AlphaConfig"));
        EXPECT_FALSE(Contains(ReadFile(_dir / "AlphaConfig.xml"), "onex")) << "nothing is written before Save";

        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        EXPECT_TRUE(Contains(ReadFile(_dir / "AlphaConfig.xml"), "onex"));
        EXPECT_FALSE(IsDirty("AlphaConfig"));
    }

    TEST_F(ConfigEditorAssetTest, SwitchingWithStagedEditsAsksFirstAndCancelKeepsTheSelection) {
        ASSERT_NO_FATAL_FAILURE(Click("AlphaConfig##"));
        ASSERT_NO_FATAL_FAILURE(EditInput(Find("##value"), "x"));

        ASSERT_NO_FATAL_FAILURE(Click("BetaConfig##"));

        EXPECT_NE(Find("Discard & Switch"), nullptr) << "the popup is open";
        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        EXPECT_EQ(Find("Discard & Switch"), nullptr) << "the popup is closed";
        EXPECT_TRUE(IsDirty("AlphaConfig"));
        EXPECT_FALSE(Document("BetaConfig").has_value());

        ASSERT_NO_FATAL_FAILURE(Click("BetaConfig##"));
        ASSERT_NO_FATAL_FAILURE(Click("Discard & Switch"));

        EXPECT_EQ(Find("Discard & Switch"), nullptr);
        EXPECT_FALSE(Document("AlphaConfig").has_value());
        ASSERT_TRUE(Document("BetaConfig").has_value());
        EXPECT_FALSE(IsDirty("BetaConfig"));
        EXPECT_FALSE(Contains(ReadFile(_dir / "AlphaConfig.xml"), "onex"));
    }

    TEST_F(ConfigEditorAssetTest, ReloadWithStagedEditsAsksFirstAndDiscardReadsTheFileAgain) {
        ASSERT_NO_FATAL_FAILURE(Click("AlphaConfig##"));
        ASSERT_NO_FATAL_FAILURE(EditInput(Find("##value"), "x"));

        ASSERT_NO_FATAL_FAILURE(Click("Reload"));

        EXPECT_NE(Find("Discard & Reload"), nullptr) << "the popup is open";
        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        EXPECT_TRUE(IsDirty("AlphaConfig"));

        WriteFile(_dir / "AlphaConfig.xml", "<AlphaConfig value=\"changed\"/>\n");
        ASSERT_NO_FATAL_FAILURE(Click("Reload"));
        ASSERT_NO_FATAL_FAILURE(Click("Discard & Reload"));

        EXPECT_FALSE(IsDirty("AlphaConfig"));
        EXPECT_STREQ(_manager.GetConfig(kAlpha).GetPugiNode().attribute("value").as_string(), "changed");
    }

    TEST_F(ConfigEditorAssetTest, SavingThePanelsOwnFileUnderThePanelKeepsThePanelAndItsSelection) {
        ASSERT_NO_FATAL_FAILURE(Click("ConfigEditorPanel##"));
        // The root's attributes come in the order of the file: id, title, ...
        ASSERT_NO_FATAL_FAILURE(EditInput(FindNth("##value", 1), "x"));
        ASSERT_TRUE(IsDirty("ConfigEditorPanel"));

        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        EXPECT_TRUE(Contains(ReadFile(_dir / "ConfigEditorPanel.xml"), "Config Editorx"));
        EXPECT_NE(ImGui::FindWindowByName("###ConfigEditor"), nullptr);
        const Optional<EditorDocumentState> row = Document("ConfigEditorPanel");
        ASSERT_TRUE(row.has_value()) << "the model that runs was dropped by the reload of its own asset";
        EXPECT_FALSE(row->dirty);
        EXPECT_NE(Find("Save"), nullptr);
    }

    TEST_F(ConfigEditorAssetTest, AConfigOfARegisteredTypeIsDrawnAsItsObjects) {
        ASSERT_NO_FATAL_FAILURE(Click("LoggerConfig##"));

        EXPECT_NE(Find("sinks[0]: ConsoleSink"), nullptr);
        EXPECT_NE(Find("colorEnabled##"), nullptr);
        EXPECT_EQ(Find("##value"), nullptr) << "no XML tree beside the objects";
        EXPECT_FALSE(IsDirty("LoggerConfig"));
    }

    TEST_F(ConfigEditorAssetTest, AFieldAndTheEnabledBoxOfAnObjectAreEditedAndSaved) {
        ASSERT_NO_FATAL_FAILURE(Click("LoggerConfig##"));

        ASSERT_NO_FATAL_FAILURE(Click("colorEnabled##"));

        EXPECT_TRUE(IsDirty("LoggerConfig"));
        ASSERT_NO_FATAL_FAILURE(Click("colorEnabled##"));
        EXPECT_FALSE(IsDirty("LoggerConfig")) << "an edit undone is no edit";

        ASSERT_NO_FATAL_FAILURE(Click("colorEnabled##"));
        ASSERT_NO_FATAL_FAILURE(Click("enabled"));
        EXPECT_EQ(ReadFile(_dir / "LoggerConfig.xml"), kTypedText) << "nothing is written before Save";
        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        const String saved = ReadFile(_dir / "LoggerConfig.xml");
        EXPECT_TRUE(Contains(saved, "colorEnabled=\"false\""));
        EXPECT_TRUE(Contains(saved, " enabled=\"false\""));
        EXPECT_FALSE(IsDirty("LoggerConfig"));
        EXPECT_NE(Find("sinks[0]: ConsoleSink"), nullptr) << "the saved config stays open";
    }

    TEST_F(ConfigEditorAssetTest, ADragOfANumberIsOneStepAndAnotherDragIsASecond) {
        ASSERT_NO_FATAL_FAILURE(Click("LoggerConfig##"));

        ASSERT_NO_FATAL_FAILURE(DragRight(FindNumber("priority")));
        const int first = Sink().GetPriority();
        ASSERT_GT(first, 1);
        ASSERT_EQ(Model().GetHistory().GetStepCount(), 1u);

        ASSERT_NO_FATAL_FAILURE(DragRight(FindNumber("priority")));
        ASSERT_GT(Sink().GetPriority(), first);
        ASSERT_EQ(Model().GetHistory().GetStepCount(), 2u);

        EXPECT_EQ(Model().Undo(), EditResult::Applied);
        EXPECT_EQ(Sink().GetPriority(), first);
        EXPECT_EQ(Model().Undo(), EditResult::Applied);
        EXPECT_EQ(Sink().GetPriority(), 1);
        EXPECT_FALSE(IsDirty("LoggerConfig"));
    }

    TEST_F(ConfigEditorAssetTest, ATypedNumberIsOneStep) {
        ASSERT_NO_FATAL_FAILURE(Click("LoggerConfig##"));
        const ImGuiItemRecord* number = FindNumber("priority");
        ASSERT_NE(number, nullptr);
        const ImVec2 point(number->CenterX(), number->CenterY());
        // A double click turns the drag field into a text field with its value selected
        ASSERT_NO_FATAL_FAILURE(ClickAt(point));
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseButtonEvent(0, true);
        Frame();
        io.AddMouseButtonEvent(0, false);
        Settle();

        // Two values on the way, as every typed character is one
        io.AddInputCharactersUTF8("4");
        Settle();
        io.AddInputCharactersUTF8("2");
        Settle();
        io.AddKeyEvent(ImGuiKey_Enter, true);
        Frame();
        io.AddKeyEvent(ImGuiKey_Enter, false);
        Settle();

        ASSERT_EQ(Sink().GetPriority(), 42);
        ASSERT_EQ(Model().GetHistory().GetStepCount(), 1u);
        EXPECT_EQ(Model().Undo(), EditResult::Applied);
        EXPECT_EQ(Sink().GetPriority(), 1);
    }

    TEST_F(ConfigEditorAssetTest, AnUndoneTextValueShowsInItsField) {
        ASSERT_NO_FATAL_FAILURE(Click("AlphaConfig##"));
        ASSERT_NO_FATAL_FAILURE(EditInput(Find("##value"), "x"));
        ASSERT_EQ(Model().GetHistory().GetStepCount(), 1u);

        EXPECT_EQ(Model().Undo(), EditResult::Applied);
        Settle();
        Pause();
        EXPECT_FALSE(IsDirty("AlphaConfig"));
        // What is typed now goes after what the field shows
        ASSERT_NO_FATAL_FAILURE(EditInput(Find("##value"), "y"));
        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        EXPECT_TRUE(Contains(ReadFile(_dir / "AlphaConfig.xml"), "\"oney\""));
    }

    TEST_F(ConfigEditorAssetTest, AValueLongerThanAnyFixedBufferIsStagedWhole) {
        const String added(1000, 'a');
        ASSERT_NO_FATAL_FAILURE(Click("AlphaConfig##"));

        ASSERT_NO_FATAL_FAILURE(EditInput(Find("##value"), added.c_str()));
        EXPECT_EQ(Staged("AlphaConfig@value"), "one" + added);

        // The field now starts from the long value
        Pause();
        ASSERT_NO_FATAL_FAILURE(EditInput(Find("##value"), "z"));
        EXPECT_EQ(Staged("AlphaConfig@value"), "one" + added + "z");
    }

    TEST_F(ConfigEditorAssetTest, TextLeftWithoutEnterIsStagedNowhereAndLeavesTheField) {
        WriteFile(_dir / "AlphaConfig.xml", "<AlphaConfig first=\"a\" second=\"b\"/>\n");
        _manager.ReloadConfig(kAlpha);
        ASSERT_NO_FATAL_FAILURE(Click("AlphaConfig##"));

        ASSERT_NO_FATAL_FAILURE(TypeInto(FindNth("##value", 1), "typed"));
        ASSERT_NO_FATAL_FAILURE(ClickOutside());
        EXPECT_FALSE(IsDirty("AlphaConfig"));
        // What is typed now goes after what the field shows
        Pause();
        ASSERT_NO_FATAL_FAILURE(EditInput(FindNth("##value", 1), "x"));
        EXPECT_EQ(Staged("AlphaConfig@second"), "bx");

        // From one field straight into the other, drawn above and then below it: each shows its own value
        Pause();
        ASSERT_NO_FATAL_FAILURE(TypeInto(FindNth("##value", 1), "typed"));
        ASSERT_NO_FATAL_FAILURE(EditInput(FindNth("##value", 0), "y"));
        Pause();
        ASSERT_NO_FATAL_FAILURE(TypeInto(FindNth("##value", 0), "typed"));
        ASSERT_NO_FATAL_FAILURE(EditInput(FindNth("##value", 1), "z"));
        EXPECT_EQ(Staged("AlphaConfig@first"), "ay");
        EXPECT_EQ(Staged("AlphaConfig@second"), "bxz");
        EXPECT_EQ(Model().GetHistory().GetStepCount(), 3u);
    }

    TEST_F(ConfigEditorAssetTest, AClickInTheWindowTakesTheUndoTargetAndTheCommandTakesTheEditBack) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        ASSERT_NO_FATAL_FAILURE(Click("LoggerConfig##"));
        ASSERT_NO_FATAL_FAILURE(Click("colorEnabled##"));
        ASSERT_TRUE(IsDirty("LoggerConfig"));
        // The focus leaves the window and the scene is the target, as after work in the Scene Editor
        ASSERT_NO_FATAL_FAILURE(ClickAt(ImVec2(kDisplaySize.x - 1.0f, kDisplaySize.y - 1.0f)));
        registry.FocusScene();
        EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);
        Settle();
        ASSERT_TRUE(IsDirty("LoggerConfig"));

        ASSERT_NO_FATAL_FAILURE(Click("LoggerConfig##"));
        EXPECT_TRUE(registry.IsTarget(Model()));
        EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);
        Settle();

        EXPECT_FALSE(IsDirty("LoggerConfig"));
    }

    TEST_F(ConfigEditorAssetTest, TheTypeComboMakesTheElementAnotherTypeAndReloadDiscardsIt) {
        ASSERT_NO_FATAL_FAILURE(Click("LoggerConfig##"));

        ASSERT_NO_FATAL_FAILURE(ClickNextTo("sinks[0]: ConsoleSink"));
        ASSERT_NO_FATAL_FAILURE(Click("OutputSink"));

        EXPECT_NE(Find("sinks[0]: OutputSink"), nullptr);
        EXPECT_EQ(Find("colorEnabled##"), nullptr) << "the fields are those of the new type";
        EXPECT_TRUE(IsDirty("LoggerConfig"));

        ASSERT_NO_FATAL_FAILURE(Click("Reload"));
        ASSERT_NO_FATAL_FAILURE(Click("Discard & Reload"));

        EXPECT_NE(Find("sinks[0]: ConsoleSink"), nullptr);
        EXPECT_FALSE(IsDirty("LoggerConfig"));
        EXPECT_EQ(ReadFile(_dir / "LoggerConfig.xml"), kTypedText);
    }

}  // namespace BECore::Tests
