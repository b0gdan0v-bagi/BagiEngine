// The shipped ThemeEditorPanel.xml in a real widget: the tokens of the shown theme, the contrast table, the buttons and the settled frame.

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/ThemeEditorPanelTestModel.h>
#include <BECore/UI/UIThemes.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/ThemeEditorPanelTestModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 8;
        constexpr StringView kPanelConfigName = "ThemeEditorPanel";
        constexpr StringView kShippedModel = "model=\"ThemeEditorPanelModel\"";
        constexpr StringView kTestModel = "model=\"ThemeEditorPanelTestModel\"";

        constexpr StringView kFile = R"(<UIThemes default="night">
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
</UIThemes>
)";
        constexpr StringView kSaveButton = " Save";
        constexpr StringView kRevertButton = " Revert";
        constexpr StringView kDuplicateButton = " Duplicate";
        constexpr StringView kNameInput = "##newName";
        /// The first channel of a colour field, which ImGui labels itself
        constexpr StringView kRedChannel = "##X";
        constexpr Color kRed{255, 0, 0, 255};

        Path ShippedFile(StringView name) {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / name;
        }

        class ThemeEditorAssetTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeEmptyDirectory(_root);
                MakeDirectory(_root / "config");
                String asset = ReadFile(ShippedFile("ThemeEditorPanel.xml"));
                const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
                ASSERT_NE(at, String::npos);
                asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
                WriteFile(_root / "config" / "ThemeEditorPanel.xml", asset);
                WriteFile(ThemeFile(), kFile);
                _files.AddContentRoot(_root);
                _files.Initialize();
                _manager.Initialize();
                _table.LoadFromXml(_manager.GetConfig("UIThemes"_intern));
                ThemeEditorPanelTestModel::configs = &_manager;
                ThemeEditorPanelTestModel::files = &_files;
                ThemeEditorPanelTestModel::table = &_table;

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
                ThemeEditorPanelTestModel::configs = nullptr;
                ThemeEditorPanelTestModel::files = nullptr;
                ThemeEditorPanelTestModel::table = nullptr;
                ThemeEditorPanelTestModel::made = nullptr;
                RemoveDirectory(_root);
            }

            [[nodiscard]] Path ThemeFile() const {
                return _root / "config" / "UIThemes.xml";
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
                ASSERT_NE(ThemeEditorPanelTestModel::made, nullptr);
                Settle();
                EditorCommandEvent::Emit(EditorCommandIds::kViewThemeEditor);
                Settle();
            }

            ThemeEditorPanelModel& Model() {
                return *ThemeEditorPanelTestModel::made;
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

            /// The lines of text the next frame of the panel draws, taken by ImGui's own log
            Vector<String> FrameLines() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::LogToBuffer();
                _widget->Update();
                const String text(ImGui::GetCurrentContext()->LogBuffer.c_str());
                ImGui::LogFinish();
                ImGui::Render();
                Vector<String> lines;
                for (size_t begin = 0; begin < text.size();) {
                    const size_t end = eastl::min(text.find('\n', begin), text.size());
                    lines.push_back(text.substr(begin, end - begin));
                    begin = end + 1;
                }
                return lines;
            }

            /// The drawn lines that carry the mark of a colour the shown theme does not define
            Vector<String> DefaultMarkedLines() {
                Vector<String> marked;
                for (const String& line : FrameLines()) {
                    if (line.find("(default)") != String::npos) {
                        marked.push_back(line);
                    }
                }
                return marked;
            }

            const ImGuiItemRecord* Find(StringView part) {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                        return &item;
                    }
                }
                return nullptr;
            }

            [[nodiscard]] size_t CountItems(StringView label) const {
                size_t count = 0;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    count += item.visible && StringView(item.label) == label ? 1 : 0;
                }
                return count;
            }

            /// Presses on the first field of this label and drags it to the right
            void Drag(StringView label) {
                const ImGuiItemRecord* const item = Find(label);
                ASSERT_NE(item, nullptr) << String(label).c_str();
                constexpr float kDragPixels = 40.0f;
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(item->CenterX(), item->CenterY());
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                Frame();
                io.AddMousePosEvent(item->CenterX() + kDragPixels, item->CenterY());
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                Settle();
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

            /// Whether a table of the last frame ends with a column of this title: the contrast table has `Result`, the tokens `Value`
            [[nodiscard]] static bool HasTableEndingWith(StringView title) {
                ImGuiContext& context = *ImGui::GetCurrentContext();
                for (int i = 0; i < context.Tables.GetMapSize(); ++i) {
                    const ImGuiTable* const table = context.Tables.TryGetMapData(i);
                    if (table != nullptr && table->LastFrameActive == context.FrameCount && StringView(ImGui::TableGetColumnName(table, table->ColumnsCount - 1)) == title) {
                        return true;
                    }
                }
                return false;
            }

            Path _root = TestTempDirectory("theme_editor_asset_panel");
            FileSystem _files;
            ConfigManager _manager{_files};
            UIThemes _table;
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            IntrusivePtr<AssetPanelWidget> _widget;
        };

    }  // namespace

    TEST_F(ThemeEditorAssetTest, TheWindowOpensFromItsCommandAndShowsTheTokensAndTheContrastTable) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(CountItems(kRedChannel), 3u) << "a colour field per token of the shown theme";
        EXPECT_TRUE(HasTableEndingWith("Value"));
        EXPECT_TRUE(HasTableEndingWith("Result"));
        ASSERT_EQ(Model().GetView().pairs.size(), 2u);
        EXPECT_EQ(Model().GetView().pairs[0].result, "Pass");
        EXPECT_EQ(Model().GetView().pairs[1].result, "Fail") << "the table binds the view's rows";
        EXPECT_EQ(Model().GetView().failingCount, 1);
    }

    TEST_F(ThemeEditorAssetTest, ThePanelIsHiddenUntilItsCommand) {
        _widget = New<AssetPanelWidget>();
        _widget->SetConfigManager(_manager);
        _widget->SetAsset(kPanelConfigName);
        const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
        ASSERT_TRUE(deserializer);
        ASSERT_TRUE(_widget->Initialize(*deserializer));
        Settle();
        EXPECT_EQ(Find(kSaveButton), nullptr);

        EditorCommandEvent::Emit(EditorCommandIds::kViewThemeEditor);
        Settle();

        EXPECT_NE(Find(kSaveButton), nullptr);
    }

    TEST_F(ThemeEditorAssetTest, ThePanelSlotIsRegisteredByItsName) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_NE(PanelSlots::GetInstance().Find("themeTokens"), nullptr);
    }

    TEST_F(ThemeEditorAssetTest, ADefaultColourIsMarkedAndEditingItDefinesItInTheTheme) {
        ASSERT_NO_FATAL_FAILURE(Start());
        Model().GetView().themeIndex = 1;
        Frame();
        Settle();

        ASSERT_EQ(Model().GetShownTheme(), "day"_intern);
        EXPECT_FALSE(Model().GetDocument().GetOwnColor("day"_intern, "accent"));
        const Vector<String> marked = DefaultMarkedLines();
        ASSERT_EQ(marked.size(), 1u) << "the other two tokens are the theme's own";
        EXPECT_NE(marked[0].find("accent"), String::npos) << marked[0].c_str();
        EXPECT_TRUE(Model().SetColor("accent", kRed));
        Settle();

        EXPECT_TRUE(Model().GetDocument().GetOwnColor("day"_intern, "accent"));
        EXPECT_TRUE(DefaultMarkedLines().empty());
    }

    TEST_F(ThemeEditorAssetTest, ADragOnAChannelSetsTheColourInTheDocumentAndTheRunningTable) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const Color before = *_table.Find("plate");

        ASSERT_NO_FATAL_FAILURE(Drag(kRedChannel));

        const Color after = *_table.Find("plate");
        EXPECT_GT(after.r, before.r);
        EXPECT_TRUE(Model().GetView().dirty);
        EXPECT_TRUE(ColorsEqual(*Model().GetDocument().GetOwnColor("night"_intern, "plate"), after));
    }

    TEST_F(ThemeEditorAssetTest, SaveAndRevertButtonsRunTheirCommands) {
        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_TRUE(Model().SetColor("plate", kRed));
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click(kRevertButton));
        EXPECT_FALSE(Model().GetView().dirty);
        EXPECT_EQ(ReadFile(ThemeFile()), kFile);

        EXPECT_TRUE(Model().SetColor("plate", kRed));
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kSaveButton));

        EXPECT_FALSE(Model().GetView().dirty);
        EXPECT_NE(ReadFile(ThemeFile()), kFile);
        EXPECT_NE(ReadFile(ThemeFile()).find("plate\" value=\"#ff0000\""), String::npos);
    }

    TEST_F(ThemeEditorAssetTest, DuplicateTakesTheNameOfTheField) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_NO_FATAL_FAILURE(Click(kNameInput));
        TypeText("dusk");
        ASSERT_NO_FATAL_FAILURE(Click(kDuplicateButton));

        EXPECT_EQ(Model().GetShownTheme(), "dusk"_intern);
        EXPECT_EQ(Model().GetView().themes.size(), 3u);
        EXPECT_TRUE(Model().GetView().newThemeName.empty());
    }

    TEST_F(ThemeEditorAssetTest, ASettledFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_TRUE(Model().SetColor("plate", kRed));
        Settle();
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
