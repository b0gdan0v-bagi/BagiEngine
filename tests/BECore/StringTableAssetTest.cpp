// The shipped StringTablePanel.xml in a real widget: the cells of the table, their commit, Save and the deletion's question.

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/StringTablePanelTestModel.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/StringTablePanelTestModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 8;
        constexpr StringView kPanelConfigName = "StringTablePanel";
        constexpr StringView kShippedModel = "model=\"StringTablePanelModel\"";
        constexpr StringView kTestModel = "model=\"StringTablePanelTestModel\"";

        constexpr StringView kFile = R"(<UIStrings default="en">
  <language id="en">
    <string key="menu.start" text="Start" />
    <string key="menu.quit" text="Quit" />
  </language>
  <language id="ru">
    <string key="menu.start" text="Начать" />
  </language>
</UIStrings>
)";
        constexpr StringView kScreen = "<ui><text text=\"{#menu.start}\"/></ui>\n";
        /// The labels of cells, a key and the buttons (an icon, a blank, the text)
        constexpr StringView kStartRu = "##menu.start:ru";
        constexpr StringView kQuitRu = "##menu.quit:ru";
        constexpr StringView kStartKey = "menu.start##key";
        constexpr StringView kSaveButton = " Save";
        constexpr StringView kDeleteButton = " Delete";
        constexpr StringView kDeleteAnyway = " Delete Anyway";
        constexpr StringView kMakePluralButton = " Make Plural";
        constexpr size_t kRu = 1;

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "StringTablePanel.xml";
        }

        class StringTableAssetTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeEmptyDirectory(_root);
                MakeDirectory(_root / "config");
                MakeDirectory(_root / "assets");
                String asset = ReadFile(ShippedAssetFile());
                const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
                ASSERT_NE(at, String::npos);
                asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
                WriteFile(_root / "config" / "StringTablePanel.xml", asset);
                WriteFile(TableFile(), kFile);
                WriteFile(_root / "assets" / "menu.ui.xml", kScreen);
                _files.AddContentRoot(_root);
                _files.Initialize();
                _manager.Initialize();
                _table.LoadFromXml(_manager.GetConfig("UIStrings"_intern));
                StringTablePanelTestModel::configs = &_manager;
                StringTablePanelTestModel::files = &_files;
                StringTablePanelTestModel::table = &_table;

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
                _widget.Reset();
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
                StringTablePanelTestModel::configs = nullptr;
                StringTablePanelTestModel::files = nullptr;
                StringTablePanelTestModel::table = nullptr;
                StringTablePanelTestModel::made = nullptr;
                RemoveDirectory(_root);
            }

            [[nodiscard]] Path TableFile() const {
                return _root / "config" / "UIStrings.xml";
            }

            /// Makes the widget and opens the panel
            void Start() {
                _widget = New<AssetPanelWidget>();
                _widget->SetConfigManager(_manager);
                _widget->SetAsset(kPanelConfigName);
                const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
                ASSERT_TRUE(deserializer);
                ASSERT_TRUE(_widget->Initialize(*deserializer));
                ASSERT_TRUE(_widget->GetHolder().Issues().empty());
                ASSERT_NE(StringTablePanelTestModel::made, nullptr);
                Settle();
                EditorCommandEvent::Emit(EditorCommandIds::kViewStringTable);
                Settle();
            }

            StringTablePanelModel& Model() {
                return *StringTablePanelTestModel::made;
            }

            Optional<StringView> RuText(StringView key) {
                const Optional<size_t> row = Model().GetDocument().FindRow(key);
                return row ? Model().GetDocument().GetText(*row, kRu) : std::nullopt;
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

            const ImGuiItemRecord* Find(StringView part) {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                        return &item;
                    }
                }
                return nullptr;
            }

            void Click(StringView part) {
                const ImGuiItemRecord* const item = Find(part);
                ASSERT_NE(item, nullptr) << String(part).c_str();
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(item->CenterX(), item->CenterY());
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                Settle();
            }

            void TypeText(const char* text) {
                ImGui::GetIO().AddInputCharactersUTF8(text);
                Settle();
            }

            void PressKey(ImGuiKey key) {
                ImGui::GetIO().AddKeyEvent(key, true);
                Frame();
                ImGui::GetIO().AddKeyEvent(key, false);
                Settle();
            }

            Path _root = TestTempDirectory("string_table_asset_panel");
            FileSystem _files;
            ConfigManager _manager{_files};
            UIStrings _table;
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            IntrusivePtr<AssetPanelWidget> _widget;
        };

    }  // namespace

    TEST_F(StringTableAssetTest, ACellIsWrittenWhenItIsLeftAndSaveWritesTheFile) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_NO_FATAL_FAILURE(Click(kQuitRu));
        TypeText("Выход");
        EXPECT_FALSE(RuText("menu.quit")) << "not before the field is left";
        PressKey(ImGuiKey_Enter);
        EXPECT_EQ(RuText("menu.quit"), StringView{"Выход"});

        ASSERT_NO_FATAL_FAILURE(Click(kSaveButton));

        EXPECT_NE(ReadFile(TableFile()).find("<string key=\"menu.quit\" text=\"Выход\""), String::npos);
        EXPECT_FALSE(Model().GetDocument().IsDirty());
    }

    // Text a cell still holds is an unsaved edit too
    TEST_F(StringTableAssetTest, AFileThatTurnsUnreadableKeepsTheCellThatIsStillEdited) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_NO_FATAL_FAILURE(Click(kQuitRu));
        TypeText("Выход");

        WriteFile(TableFile(), "<Strings/>\n");
        ASSERT_TRUE(_manager.ReloadConfig("UIStrings"_intern));
        Settle();
        PressKey(ImGuiKey_Enter);

        EXPECT_EQ(RuText("menu.quit"), StringView{"Выход"});
    }

    // The clicked cell is drawn before the one that had the keyboard, which must not lose its text for that
    TEST_F(StringTableAssetTest, AClickOnAnEarlierCellKeepsWhatWasTyped) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_NO_FATAL_FAILURE(Click(kQuitRu));
        TypeText("Выход");
        ASSERT_NO_FATAL_FAILURE(Click(kStartRu));

        EXPECT_EQ(RuText("menu.quit"), StringView{"Выход"});
        EXPECT_EQ(RuText("menu.start"), StringView{"Начать"});
    }

    TEST_F(StringTableAssetTest, AVisitOfAMissingCellMakesNoTranslation) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_NO_FATAL_FAILURE(Click(kQuitRu));
        ASSERT_NO_FATAL_FAILURE(Click(kStartRu));
        ASSERT_NO_FATAL_FAILURE(Click(kStartKey));

        EXPECT_FALSE(RuText("menu.quit"));
        EXPECT_FALSE(Model().GetDocument().IsDirty());
    }

    // Save is on as soon as a cell holds a change, and the click that leaves the cell for it saves that text
    TEST_F(StringTableAssetTest, SaveTakesTheCellThatIsStillEdited) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_NO_FATAL_FAILURE(Click(kQuitRu));
        TypeText("Выход");
        ASSERT_NO_FATAL_FAILURE(Click(kSaveButton));

        EXPECT_NE(ReadFile(TableFile()).find("text=\"Выход\""), String::npos);
    }

    // The leave question counts the editor's documents, so what is typed in a cell that was not left yet has to be one of them
    TEST_F(StringTableAssetTest, TheTextOfACellStillEditedIsAnUnsavedDocumentAndSaveAllWritesIt) {
        ASSERT_NO_FATAL_FAILURE(Start());
        EditorDocuments& documents = CoreManager::GetEditorDocuments();

        ASSERT_NO_FATAL_FAILURE(Click(kQuitRu));
        EXPECT_FALSE(HasUnsavedEdits(documents, false)) << "a visit is no edit";
        TypeText("Выход");
        ASSERT_FALSE(Model().GetDocument().IsDirty());
        EXPECT_TRUE(HasUnsavedEdits(documents, false));

        documents.SaveAll();

        EXPECT_NE(ReadFile(TableFile()).find("text=\"Выход\""), String::npos);
        EXPECT_FALSE(HasUnsavedEdits(documents, false));
    }

    TEST_F(StringTableAssetTest, ADeletionOfANamedKeyIsAskedInAPopup) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_NO_FATAL_FAILURE(Click(kStartKey));
        EXPECT_EQ(Model().GetDocument().GetRowCount(), 2u);
        ASSERT_NO_FATAL_FAILURE(Click(kDeleteButton));
        EXPECT_EQ(Model().GetDocument().GetRowCount(), 2u);
        ASSERT_NO_FATAL_FAILURE(Click(kDeleteAnyway));

        EXPECT_FALSE(Model().GetDocument().FindRow("menu.start"));
    }

    TEST_F(StringTableAssetTest, AKeyIsMadePluralAndOnlyTheFormsOfALanguageTakeText) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_NO_FATAL_FAILURE(Click(kStartKey));
        ASSERT_NO_FATAL_FAILURE(Click(kMakePluralButton));
        ASSERT_NO_FATAL_FAILURE(Click("##menu.start:ru:few"));
        TypeText("Начала");
        PressKey(ImGuiKey_Enter);
        ASSERT_NO_FATAL_FAILURE(Click("##menu.start:en:few"));
        TypeText("x");
        PressKey(ImGuiKey_Enter);

        const Optional<size_t> row = Model().GetDocument().FindRow("menu.start");
        ASSERT_TRUE(row);
        EXPECT_EQ(Model().GetDocument().GetText(*row, kRu, UIPluralCategory::Few), StringView{"Начала"});
        EXPECT_EQ(Model().GetDocument().GetText(*row, kRu, UIPluralCategory::Other), StringView{"Начать"});
        EXPECT_FALSE(Model().GetDocument().GetText(*row, 0, UIPluralCategory::Few)) << "en takes no few";

        _index.Disarm();
        Settle();
        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(StringTableAssetTest, ASettledFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_NO_FATAL_FAILURE(Click(kStartKey));
        ASSERT_NO_FATAL_FAILURE(Click(kQuitRu));
        TypeText("a");
        _index.Disarm();
        for (int i = 0; i < kSteadyFrames; ++i) {
            Frame();
        }

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
