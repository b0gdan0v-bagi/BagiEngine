// The rows of lists and trees are as tall as a button in the Touch profile, drawn by the real panel interpreter and hierarchy panel in an ImGui context with no
// backend. The item drawn last is the one measured: each case draws a single row.

#include <BECore/PanelInterpreterProbe.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/SceneEditor/HierarchyPanel.h>
#include <Widgets/SceneEditor/HierarchySource.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{800.0f, 600.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr const char* kHostName = "##Targets";

        constexpr const char* kSelectableList = R"(
<PanelAsset id="Pick" title="Pick">
  <sources><source name="probe" model="Probe"/></sources>
  <elements>
    <element type="PanelTable" id="rows" source="probe.rows" header="false">
      <columns>
        <column type="Selectable" id="name" field="name"/>
      </columns>
    </element>
  </elements>
</PanelAsset>)";

        /// A tree of one row, with nothing the panel could edit
        class OneRowSource final : public IHierarchySource {
        public:
            [[nodiscard]] HierarchyRow GetRoot() const override {
                return {const_cast<int*>(&_row)};
            }
            [[nodiscard]] size_t GetChildCount(HierarchyRow) const override {
                return 0;
            }
            [[nodiscard]] HierarchyRow GetChild(HierarchyRow, size_t) const override {
                return {};
            }
            [[nodiscard]] const char* GetName(HierarchyRow) const override {
                return "root";
            }
            [[nodiscard]] const char* GetIcon(HierarchyRow) const override {
                return "";
            }
            [[nodiscard]] const void* GetId(HierarchyRow row) const override {
                return row.handle;
            }
            [[nodiscard]] bool IsHidden(HierarchyRow) const override {
                return false;
            }
            [[nodiscard]] bool HasComponent(HierarchyRow, StringView) const override {
                return false;
            }
            void CollectComponentTypes(Vector<String>&) const override {}
            [[nodiscard]] bool IsSelected(HierarchyRow) const override {
                return false;
            }
            void Click(HierarchyRow, uint32_t) override {}
            [[nodiscard]] SceneNode* EditableNode(HierarchyRow) const override {
                return nullptr;
            }

        private:
            int _row = 0;
        };

    }  // namespace

    class PhoneTouchTargetsTest : public ::testing::Test {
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
            _handle = _sources.Register("probe", [this] { return TypedRef::Of(_probe); });
            _probe.rows.resize(1);
            _probe.rows[0].name = "alpha";
        }

        void TearDown() override {
            _handle.Reset();
            _interpreter.Prepare(IntrusivePtr<PanelAsset>{});
            SetActiveImGuiSizeProfile(ImGuiSizeProfile::Pointer);
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        /// The profile as the layout widget puts it in force: the active one for the helpers, the style for the sizes
        void UseProfile(ImGuiSizeProfile profile) {
            SetActiveImGuiSizeProfile(profile);
            ImGuiStyle& style = ImGui::GetStyle();
            ApplyImGuiTheme(style, 1.0f, profile);
            style.FontScaleDpi = GetImGuiFontFactor(profile);
        }

        /// Runs frames in a window of its own and gives the rectangle of the item drawn last in the last one
        ImRect LastItemOf(FunctionRef<void()> draw) {
            ImRect rect;
            for (int i = 0; i < kSettleFrames; ++i) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kDisplaySize);
                ImGui::Begin(kHostName, nullptr, ImGuiWindowFlags_NoSavedSettings);
                draw();
                rect = ImGui::GetCurrentContext()->LastItemData.Rect;
                ImGui::End();
                ImGui::Render();
            }
            return rect;
        }

        ImRect SelectableCell() {
            const PanelLoadResult loaded = LoadPanelAsset(kSelectableList);
            EXPECT_TRUE(loaded.asset);
            if (!loaded.asset) {
                return {};
            }
            _interpreter.Prepare(loaded.asset);
            return LastItemOf([this] { _interpreter.Draw(_sources, _result, nullptr); });
        }

        ImRect HierarchyRowRect() {
            OneRowSource source;
            HierarchyState state;
            return LastItemOf([&] { HierarchyPanel::Draw(source, state); });
        }

        static float FrameHeightNow() {
            ImGui::NewFrame();
            const float height = ImGui::GetFrameHeight();
            ImGui::EndFrame();
            return height;
        }

        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        InterpreterProbe _probe;
        PanelDataSources _sources;
        PanelSourceHandle _handle;
        PanelInterpreter _interpreter;
        PanelDrawResult _result;
    };

    TEST_F(PhoneTouchTargetsTest, TheHelpersAskForAFrameInTouchAndNothingInPointer) {
        UseProfile(ImGuiSizeProfile::Pointer);
        EXPECT_EQ(TouchRowSize().x, 0.0f);
        EXPECT_EQ(TouchRowSize().y, 0.0f);
        EXPECT_EQ(TouchTreeNodeFlags(), ImGuiTreeNodeFlags_None);

        UseProfile(ImGuiSizeProfile::Touch);
        ImGui::NewFrame();
        const ImVec2 size = TouchRowSize();
        const float frame = ImGui::GetFrameHeight();
        ImGui::EndFrame();
        EXPECT_EQ(size.x, 0.0f) << "the width stays the cell's";
        EXPECT_EQ(size.y, frame);
        EXPECT_NE(TouchTreeNodeFlags() & ImGuiTreeNodeFlags_FramePadding, 0);
    }

    TEST_F(PhoneTouchTargetsTest, ASelectableCellOfAPanelAssetIsAFrameHighInTouchAndTheTextHighInPointer) {
        UseProfile(ImGuiSizeProfile::Pointer);
        const ImRect pointer = SelectableCell();
        const float pointerHeight = pointer.GetHeight() - ImGui::GetStyle().ItemSpacing.y;
        EXPECT_LT(pointerHeight, FrameHeightNow());

        UseProfile(ImGuiSizeProfile::Touch);
        const ImRect touch = SelectableCell();
        // ImGui widens the rectangle of a Selectable by the item spacing so that rows touch
        EXPECT_GE(touch.GetHeight() - ImGui::GetStyle().ItemSpacing.y, FrameHeightNow());
        EXPECT_GT(touch.GetWidth(), 0.0f);
    }

    TEST_F(PhoneTouchTargetsTest, AHierarchyRowIsAFrameHighInTouchAndShorterInPointer) {
        UseProfile(ImGuiSizeProfile::Pointer);
        const ImRect pointer = HierarchyRowRect();
        EXPECT_LT(pointer.GetHeight(), FrameHeightNow());

        UseProfile(ImGuiSizeProfile::Touch);
        const ImRect touch = HierarchyRowRect();
        EXPECT_GE(touch.GetHeight(), FrameHeightNow());
    }

}  // namespace BECore::Tests
