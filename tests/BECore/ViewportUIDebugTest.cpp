// The UI debug overlays of the viewport (Viewport/ViewportUIDebug), in an ImGui context with no backend.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIStrings.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/Viewport/ViewportUIDebug.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{800.0f, 600.0f};
        constexpr float kBarHeight = 48.0f;
        constexpr const char* kFindingsWindow = "UI Findings";

        constexpr StringView kKey = "test.viewportUIDebug.label";

        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIPanel" name="Plate" x="10" y="10" width="200" height="100" color="10,20,30,200"/>
          <element type="UIElement" name="Label" x="10" y="200" width="120" height="40">
            <components><component type="UITextComponent" text="{#test.viewportUIDebug.label}" fontSize="20"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class ViewportUIDebugTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _manager->DrawAll();

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                SetActiveImGuiFonts(LoadImGuiFonts(io, _buffers));
            }

            void TearDown() override {
                SetActiveEditorLayout(EditorLayoutKind::Desktop);
                ClearPhonePageArea();
                _overlays.Release();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
                _manager.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            /// The vertices the element rects add to a draw list in one frame
            int DrawnVertices() {
                ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
                ImGui::NewFrame();
                ImDrawList& drawList = *ImGui::GetBackgroundDrawList();
                const ViewportFrame frame{.imageMin = {0.0f, 0.0f}, .imageMax = kDisplaySize, .origin = {0.0f, 0.0f}, .end = kDisplaySize};
                PreviewOverlays overlays;
                overlays.elementRects = true;
                _overlays.Collect(_manager->GetActiveScene(), [](const SceneNode*) { return true; });
                const int before = drawList.VtxBuffer.Size;
                _overlays.Draw(drawList, frame, overlays, false, false, {});
                const int drawn = drawList.VtxBuffer.Size - before;
                ImGui::Render();
                return drawn;
            }

            /// The vertices the text-fit highlight alone adds, with every overlay off
            int HighlightVertices() {
                ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
                ImGui::NewFrame();
                ImDrawList& drawList = *ImGui::GetBackgroundDrawList();
                const ViewportFrame frame{.imageMin = {0.0f, 0.0f}, .imageMax = kDisplaySize, .origin = {0.0f, 0.0f}, .end = kDisplaySize};
                _overlays.Collect(_manager->GetActiveScene(), [](const SceneNode*) { return true; });
                const int before = drawList.VtxBuffer.Size;
                _overlays.Draw(drawList, frame, {}, true, false, {});
                const int drawn = drawList.VtxBuffer.Size - before;
                ImGui::Render();
                return drawn;
            }

            /// One frame that draws the overlays and then the findings window, as the viewport does; returns whether the window stays open
            bool FindingsFrame(const Optional<ImVec2>& topRight = std::nullopt) {
                ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
                ImGui::NewFrame();
                const ViewportFrame frame{.imageMin = {0.0f, 0.0f}, .imageMax = kDisplaySize, .origin = {0.0f, 0.0f}, .end = kDisplaySize};
                PreviewOverlays overlays;
                overlays.findings = true;
                _overlays.Collect(_manager->GetActiveScene(), [](const SceneNode*) { return true; });
                _overlays.Draw(*ImGui::GetBackgroundDrawList(), frame, overlays, false, false, {});
                const bool open = _overlays.DrawFindingsWindow(topRight);
                ImGui::Render();
                return open;
            }

            IntrusivePtr<UICanvasComponent> Canvas() const {
                return Require(_manager->GetActiveScene()).GetRootNode().GetChildren()[0]->GetComponent<UICanvasComponent>();
            }

            ImGuiFontBuffers _buffers;
            IntrusivePtr<SceneManager> _manager;
            ViewportUIDebug _overlays;
        };

    }  // namespace

    TEST_F(ViewportUIDebugTest, ADisabledCanvasGetsNoOverlayUntilItIsEnabledAgain) {
        ASSERT_GT(DrawnVertices(), 0);

        Require(Canvas()).SetEnabled(false);
        EXPECT_EQ(DrawnVertices(), 0);

        Require(Canvas()).SetEnabled(true);
        EXPECT_GT(DrawnVertices(), 0);
    }

    TEST_F(ViewportUIDebugTest, ACanvasOfANodeThatIsNotVisibleGetsNoOverlay) {
        ASSERT_GT(DrawnVertices(), 0);

        Require(Canvas()).GetNode().SetVisible(false);
        EXPECT_EQ(DrawnVertices(), 0);

        Require(Canvas()).GetNode().SetVisible(true);
        EXPECT_GT(DrawnVertices(), 0);
    }

    // A switch of the language runs no layout, so the marks cannot wait for one
    TEST_F(ViewportUIDebugTest, TheTextFitHighlightFollowsALanguageSwitch) {
        UIStrings& strings = CoreManager::GetUIStrings();
        strings.Clear();
        ASSERT_TRUE(strings.Set("en"_intern, kKey, "Go"));
        ASSERT_TRUE(strings.Set("ru"_intern, kKey, "A translation far too long for the room of this label"));
        EXPECT_EQ(HighlightVertices(), 0);

        EXPECT_TRUE(strings.SetLanguage("ru"_intern));
        EXPECT_GT(HighlightVertices(), 0);

        EXPECT_TRUE(strings.SetLanguage("en"_intern));
        EXPECT_EQ(HighlightVertices(), 0);

        strings.Clear();
    }

    TEST_F(ViewportUIDebugTest, TheFindingsWindowKeepsItsSizeInDesktopAndFillsTheAreaUnderTheBarInPhone) {
        for (int i = 0; i < 3; ++i) {
            EXPECT_TRUE(FindingsFrame());
        }
        const ImGuiWindow* const window = ImGui::FindWindowByName(kFindingsWindow);
        ASSERT_NE(window, nullptr);
        EXPECT_EQ(window->Size.x, 420.0f);
        EXPECT_EQ(window->Size.y, 300.0f);

        SetActiveEditorLayout(EditorLayoutKind::Phone);
        SetPhonePageArea({}, kBarHeight);
        for (int i = 0; i < 3; ++i) {
            EXPECT_TRUE(FindingsFrame());
        }

        EXPECT_EQ(window->Pos.x, 0.0f);
        EXPECT_EQ(window->Pos.y, kBarHeight);
        EXPECT_EQ(window->Size.x, kDisplaySize.x);
        EXPECT_EQ(window->Size.y, kDisplaySize.y - kBarHeight);
        EXPECT_FALSE(window->Flags & ImGuiWindowFlags_NoTitleBar);

        // The button at the right end of the title bar is the way back to the page
        const ImRect title = window->TitleBarRect();
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(title.Max.x - ImGui::GetStyle().FramePadding.x - ImGui::GetFontSize() * 0.5f, title.GetCenter().y);
        EXPECT_TRUE(FindingsFrame());
        io.AddMouseButtonEvent(0, true);
        EXPECT_TRUE(FindingsFrame());
        io.AddMouseButtonEvent(0, false);
        EXPECT_FALSE(FindingsFrame());
    }

    TEST_F(ViewportUIDebugTest, TheFindingsWindowAppearsEachTimeUnderTheGivenPointInDesktopOnly) {
        const ImVec2 topRight(600.0f, 80.0f);
        for (int i = 0; i < 3; ++i) {
            EXPECT_TRUE(FindingsFrame(topRight));
        }
        ImGuiWindow* const window = ImGui::FindWindowByName(kFindingsWindow);
        ASSERT_NE(window, nullptr);
        EXPECT_EQ(window->Pos.x, topRight.x - window->Size.x);
        EXPECT_EQ(window->Pos.y, topRight.y);

        // While it stays on screen it is the person's to move
        ImGui::SetWindowPos(kFindingsWindow, ImVec2(20.0f, 200.0f));
        EXPECT_TRUE(FindingsFrame(topRight));
        EXPECT_EQ(window->Pos.x, 20.0f);
        EXPECT_EQ(window->Pos.y, 200.0f);

        // A frame without it, and it appears again
        DrawnVertices();
        EXPECT_TRUE(FindingsFrame(topRight));
        EXPECT_EQ(window->Pos.x, topRight.x - window->Size.x);
        EXPECT_EQ(window->Pos.y, topRight.y);

        SetActiveEditorLayout(EditorLayoutKind::Phone);
        SetPhonePageArea({}, kBarHeight);
        DrawnVertices();
        for (int i = 0; i < 3; ++i) {
            EXPECT_TRUE(FindingsFrame(topRight));
        }
        EXPECT_EQ(window->Pos.x, 0.0f);
        EXPECT_EQ(window->Pos.y, kBarHeight);
    }

}  // namespace BECore::Tests
