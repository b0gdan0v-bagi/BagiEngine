#include <BECore/Cook/ContentCook.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutSource.h>
#include <Widgets/EditorLayout/PhonePanelTable.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <Widgets/Profiler/ProfilerPanelModel.h>
#include <Widgets/SceneEditor/FieldHelpPanelModel.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 1400.0f};
        constexpr ImVec2 kWindowSize{900.0f, 1300.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr StringView kPhoneTerm = "layout.phone";
        constexpr size_t kSixColumns = 6;
        constexpr size_t kTwoColumns = 2;

        Path PanelsFolder() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        }

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        /// The shipped asset under the real predicates: an issue fails the test
        IntrusivePtr<PanelAsset> LoadShipped(StringView stem) {
            const FunctionRef<bool(StringView)> knownCommand(IsKnownCommand);
            const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
            PanelValidationContext context;
            context.isKnownCommand = knownCommand;
            context.isKnownModel = knownModel;
            const String file = Format("{}Panel.xml", stem);
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(PanelsFolder() / file), context);
            for (const PanelIssue& issue : loaded.issues) {
                ADD_FAILURE() << file.c_str() << ": " << issue.where.c_str() << ": " << issue.message.c_str();
            }
            return loaded.asset;
        }

    }  // namespace

    /// The shipped Profiler and Field Help drawn by the interpreter in an ImGui context with no backend, under the source `layout` of the Desktop and of the Phone layout
    class PhoneSimplifiedAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());
            // The `layout` source is global, as the widget's registry has the global one behind it
            _sources.SetParent(&PanelDataSources::GetInstance());
        }

        void TearDown() override {
            _handle.Reset();
            _interpreter.Prepare(IntrusivePtr<PanelAsset>{});
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        void Show(const IntrusivePtr<PanelAsset>& asset) {
            ASSERT_TRUE(asset);
            _windowName = Format("{}###{}", asset->title, asset->id);
            _interpreter.Prepare(asset);
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kWindowSize);
            if (ImGui::Begin(_windowName.c_str())) {
                _interpreter.Draw(_sources, _result, nullptr);
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        [[nodiscard]] bool Drew(StringView part) const {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (Contains(item.label, part)) {
                    return true;
                }
            }
            return false;
        }

        /// The column counts of the tables the last frame drew
        [[nodiscard]] static Vector<size_t> DrawnTableColumns() {
            Vector<size_t> columns;
            ImGuiContext& g = *ImGui::GetCurrentContext();
            for (int i = 0; i < g.Tables.GetMapSize(); ++i) {
                const ImGuiTable* const table = g.Tables.TryGetMapData(i);
                if (table != nullptr && table->LastFrameActive == g.FrameCount) {
                    columns.push_back(static_cast<size_t>(table->ColumnsCount));
                }
            }
            return columns;
        }

        PanelDataSources _sources;
        PanelSourceHandle _handle;
        PanelInterpreter _interpreter;
        PanelDrawResult _result;
        ImGuiItemIndex _index;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        String _windowName;
        FieldHelpPanelView _help;
        ProfilerPanelView _profiler;
    };

    TEST_F(PhoneSimplifiedAssetTest, ThePhoneProfilerLeavesOutTheWideSectionsAndKeepsThePauseRowAndMemory) {
        // With a frame in the ring the pause row and the bars are the ones drawn
        _profiler.hasFrames = true;
        ProfilerPanelView* const profiler = &_profiler;
        _handle = _sources.Register("profiler", [profiler] { return TypedRef::Of(*profiler); });
        ASSERT_NO_FATAL_FAILURE(Show(LoadShipped("Profiler")));
        EditorLayoutSource layout;
        const char* const wide[] = {"Timeline", "Zones", "Spikes", "Allocations per zone", "Chrome trace"};

        layout.Set(EditorLayoutKind::Desktop);
        Settle();
        EXPECT_TRUE(Drew("Timeline")) << "the Desktop layout draws the Timeline section";
        EXPECT_TRUE(Drew("Memory"));
        EXPECT_TRUE(Drew("Pause"));

        layout.Set(EditorLayoutKind::Phone);
        Settle();
        for (const char* const section : wide) {
            EXPECT_FALSE(Drew(section)) << "the Phone Profiler draws " << section;
        }
        EXPECT_TRUE(Drew("Memory"));
        EXPECT_TRUE(Drew("Pause"));
    }

    TEST_F(PhoneSimplifiedAssetTest, TheWideSectionsOfTheProfilerNameTheLayoutInTheirCondition) {
        const IntrusivePtr<PanelAsset> asset = LoadShipped("Profiler");
        ASSERT_TRUE(asset);
        for (const IntrusivePtr<PanelElement>& element : asset->elements) {
            const bool wide = element->id == "timeline" || element->id == "zones" || element->id == "spikes" || element->id == "zoneAllocs" || element->id == "trace";
            EXPECT_EQ(Contains(element->visible, "!layout.phone"), wide) << element->id.c_str();
        }
    }

    TEST_F(PhoneSimplifiedAssetTest, ThePhoneFieldHelpDrawsTheTwoColumnTableAndTheDesktopOneTheSixColumnTable) {
        _help.hasRows = true;
        _help.rows.resize(2);
        _help.rows[0].name = "alpha";
        _help.rows[0].description = "First";
        _help.rows[1].name = "beta";
        _help.rows[1].description = "Second";
        FieldHelpPanelView* const help = &_help;
        _handle = _sources.Register("help", [help] { return TypedRef::Of(*help); });
        ASSERT_NO_FATAL_FAILURE(Show(LoadShipped("FieldHelp")));
        EditorLayoutSource layout;

        layout.Set(EditorLayoutKind::Desktop);
        Settle();
        const Vector<size_t> desktop = DrawnTableColumns();
        ASSERT_EQ(desktop.size(), 1u);
        EXPECT_EQ(desktop[0], kSixColumns);

        layout.Set(EditorLayoutKind::Phone);
        Settle();
        const Vector<size_t> phone = DrawnTableColumns();
        ASSERT_EQ(phone.size(), 1u);
        EXPECT_EQ(phone[0], kTwoColumns);
        EXPECT_TRUE(Drew("alpha")) << "a field is still a row to select";
    }

    /// A panel is `Simplified` for a reason that is in its asset, and an asset that asks about the Phone layout is `Simplified` in the table
    TEST(PhoneSimplifiedTableTest, EveryRowThatIsSimplifiedHasAnAssetThatNamesTheLayoutAndNoOtherAssetDoes) {
        String error;
        const Vector<Path> files = ListContentFiles(PanelsFolder(), error);
        ASSERT_TRUE(error.empty()) << error.c_str();
        for (const PhonePanelRow& row : GetPhonePanelTable()) {
            const String id(row.id.ToStringView());
            const String name = Format("{}Panel.xml", id);
            bool hasAsset = false;
            for (const Path& file : files) {
                hasAsset = hasAsset || file.View() == StringView(name);
            }
            if (row.policy == PhonePolicy::Simplified) {
                ASSERT_TRUE(hasAsset) << id.c_str() << " is Simplified and has no asset";
            }
            if (!hasAsset) {
                continue;
            }
            const bool readsLayout = Contains(ReadFile(PanelsFolder() / name), kPhoneTerm);
            EXPECT_EQ(readsLayout, row.policy == PhonePolicy::Simplified) << id.c_str() << ": an asset reads `layout.phone` exactly when its row is Simplified";
        }
    }

}  // namespace BECore::Tests
