#include <BECore/AssetViewTestSupport.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/UI/UIDocument.h>
#include <BECore/UI/UIVars.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/UIInputEvents.h>
#include <Widgets/AssetInspector/UIDocumentAssetInspector.h>
#include <Widgets/AssetInspector/UIDocumentPreview.h>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kListed = "assets/inspected.ui.xml";
        constexpr const char* kUnknown = "assets/inspected_unknown.ui.xml";
        constexpr const char* kLoadFailure = "could not be loaded";
        constexpr const char* kNoTargetLine = "cannot make a target";

        constexpr Color kPanel{200, 10, 10, 255};
        constexpr Color kButton{10, 200, 10, 255};
        constexpr Color kLeaving{10, 10, 200, 255};
        constexpr Color kFill{250, 250, 10, 255};
        constexpr Color kOther{10, 250, 250, 255};
        constexpr Color kFromSheet{0x11, 0x22, 0x33, 255};
        constexpr Color kFromNewSheet{0x44, 0x55, 0x66, 255};
        constexpr float kTolerance = 0.5f;
        constexpr float kBarWidth = 200.0f;

        // A panel the portrait variant moves, a button, an element the same variant hides with a long transition, and a bar bound to a variable
        constexpr const char* kScreenXml = R"(<ui>
  <elements>
    <element type="UIElement" name="Panel" anchor="TopLeft" x="16" y="16" width="220" height="96" color="200,10,10,255"/>
    <element type="UIElement" name="Button" anchor="TopLeft" x="300" y="16" width="100" height="40" color="10,200,10,255">
      <components><component type="UIInputClicker" action="PreviewPress" stateLook="false"/></components>
    </element>
    <element type="UIElement" name="Leaving" anchor="TopLeft" x="16" y="200" width="50" height="50" color="10,10,200,255">
      <components><component type="UITransitionComponent" duration="5"/></components>
    </element>
    <element type="UIProgressBar" name="Bar" anchor="TopLeft" x="16" y="300" width="200" height="20" bind="previewTest.fill" fillColor="250,250,10,255"/>
  </elements>
  <variants>
    <variant when="orientation:portrait">
      <overrides><set element="Panel" anchor="Top" x="0" y="16" width="90%"/><set element="Leaving" visible="false"/></overrides>
    </variant>
  </variants>
</ui>)";

        constexpr const char* kOtherXml = R"(<ui><elements><element type="UIElement" anchor="TopLeft" x="0" y="0" width="10" height="10" color="10,250,250,255"/></elements></ui>)";

        /// What a case sees of the targets its renderers made
        struct TargetTally {
            int asked = 0;
            int alive = 0;
            int releasedInTheFrameThatShowedIt = 0;
        };

        class ProbeTarget : public IRenderTarget {
        public:
            ProbeTarget(uint32_t width, uint32_t height, TargetTally& tally) : _tally(tally), _width(width), _height(height) {
                ++_tally.alive;
            }
            ~ProbeTarget() override {
                --_tally.alive;
                if (ImGui::GetCurrentContext() != nullptr && _shownFrame == ImGui::GetFrameCount()) {
                    ++_tally.releasedInTheFrameThatShowedIt;
                }
            }

            uint32_t GetWidth() const override {
                return _width;
            }
            uint32_t GetHeight() const override {
                return _height;
            }
            void* GetImGuiTextureId() const override {
                if (ImGui::GetCurrentContext() != nullptr) {
                    _shownFrame = ImGui::GetFrameCount();
                }
                return const_cast<ProbeTarget*>(this);
            }

        private:
            TargetTally& _tally;
            uint32_t _width;
            uint32_t _height;
            mutable int _shownFrame = -1;
        };

        /// A recording renderer with render targets: while one is bound its size is the output's
        class TargetRenderer : public RecordingRenderer {
        public:
            explicit TargetRenderer(TargetTally& tally) : _tally(tally) {}

            IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t targetWidth, uint32_t targetHeight) override {
                ++_tally.asked;
                if (refuses) {
                    return {};
                }
                return New<ProbeTarget>(targetWidth, targetHeight, _tally);
            }
            void SetRenderTarget(IRenderTarget* target) override {
                RecordingRenderer::SetRenderTarget(target);
                bound = target;
                width = static_cast<float>(target->GetWidth());
                height = static_cast<float>(target->GetHeight());
                firstCallOfThePass = calls.size();
                ++passes;
            }
            void UnsetRenderTarget() override {
                RecordingRenderer::UnsetRenderTarget();
                bound = nullptr;
                width = kWindowWidth;
                height = kWindowHeight;
                callsAfterThePass = calls.size();
            }

            static constexpr float kWindowWidth = 800.0f;
            static constexpr float kWindowHeight = 600.0f;

            bool refuses = false;
            const IRenderTarget* bound = nullptr;
            size_t firstCallOfThePass = 0;
            size_t callsAfterThePass = 0;
            int passes = 0;

        private:
            TargetTally& _tally;
        };

        /// The first rect of @p color the renderer was asked to fill
        Optional<Rect> FindFill(const RecordingRenderer& renderer, const Color& color) {
            for (const DrawCall& call : renderer.calls) {
                if (call.kind == DrawKind::Rect && ColorsEqual(call.color, color)) {
                    return call.rect;
                }
            }
            return std::nullopt;
        }

        void ExpectRect(const Optional<Rect>& rect, float x, float y, float w, float h) {
            ASSERT_TRUE(rect.has_value());
            EXPECT_NEAR(rect->x, x, kTolerance);
            EXPECT_NEAR(rect->y, y, kTolerance);
            EXPECT_NEAR(rect->w, w, kTolerance);
            EXPECT_NEAR(rect->h, h, kTolerance);
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    /// The pure half, over documents of a folder of its own that the engine's resource manager reads by their absolute paths
    class UIDocumentPreviewTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            CoreManager::GetUIVars().Clear();
            for (const String& path : _written) {
                CoreManager::GetResourceManager().Evict(StringView(path.data(), path.size()));
            }
        }

        String Write(const char* name, const char* content) {
            const String path = _temp.Write(name, content);
            _written.push_back(path);
            return path;
        }

        UIDocumentPreview MakePreview(const char* name, const char* content) {
            return UIDocumentPreview(PoolString::Intern(Write(name, content)));
        }

        /// A render of its own, so the calls are those of this one alone
        const IRenderTarget* Render(UIDocumentPreview& preview) {
            _renderer->ClearCalls();
            return preview.Render(*_renderer);
        }

        TestTempFolder _temp{"BagiEngineUIPreviewTest"};
        Vector<String> _written;
        TargetTally _targets;
        IntrusivePtr<TargetRenderer> _renderer = New<TargetRenderer>(_targets);
    };

    TEST_F(UIDocumentPreviewTest, TheScreenIsDrawnIntoATargetOfItsOwnInBothShapes) {
        UIDocumentPreview preview = MakePreview("shapes.ui.xml", kScreenXml);

        const IRenderTarget* target = Render(preview);
        ASSERT_NE(target, nullptr);
        EXPECT_EQ(target->GetWidth(), 1280u);
        EXPECT_EQ(target->GetHeight(), 720u);
        EXPECT_TRUE(preview.GetProblem().empty());
        EXPECT_EQ(_renderer->firstCallOfThePass, 0u);
        EXPECT_EQ(_renderer->callsAfterThePass, _renderer->calls.size()) << "nothing is drawn outside the target";
        ExpectRect(FindFill(*_renderer, kPanel), 16.0f, 16.0f, 220.0f, 96.0f);
        EXPECT_TRUE(FindFill(*_renderer, kLeaving).has_value());

        preview.SetPortrait(true);
        target = Render(preview);
        ASSERT_NE(target, nullptr);
        EXPECT_EQ(target->GetWidth(), 720u);
        EXPECT_EQ(target->GetHeight(), 1280u);
        EXPECT_EQ(_targets.alive, 1) << "the target of the other shape is gone";
        ExpectRect(FindFill(*_renderer, kPanel), 36.0f, 16.0f, 648.0f, 96.0f);
        EXPECT_FALSE(FindFill(*_renderer, kLeaving).has_value()) << "the screen is settled: a hide with a long transition is over at once";

        preview.SetPortrait(false);
        ASSERT_NE(Render(preview), nullptr);
        const Optional<Rect> shownAgain = FindFill(*_renderer, kLeaving);
        EXPECT_TRUE(shownAgain.has_value()) << "and so is a show, at full opacity";
        EXPECT_EQ(preview.GetReadCount(), 1u);
    }

    TEST_F(UIDocumentPreviewTest, TheRendererIsLeftAsItWas) {
        UIDocumentPreview preview = MakePreview("state.ui.xml", kScreenXml);
        ViewTransform view;
        view.scale = 2.0f;
        view.offsetX = 5.0f;
        view.offsetY = 7.0f;
        _renderer->SetViewTransform(view);
        _renderer->SetOpacity(0.25f);

        ASSERT_NE(Render(preview), nullptr);

        // The screen is drawn with the canvas's own transform and at full opacity
        ExpectRect(FindFill(*_renderer, kPanel), 16.0f, 16.0f, 220.0f, 96.0f);
        EXPECT_EQ(_renderer->bound, nullptr);
        EXPECT_EQ(_renderer->GetViewTransform().scale, view.scale);
        EXPECT_EQ(_renderer->GetViewTransform().offsetX, view.offsetX);
        EXPECT_EQ(_renderer->GetViewTransform().offsetY, view.offsetY);
        EXPECT_EQ(_renderer->GetOpacity(), 0.25f);
        EXPECT_EQ(_renderer->GetClipDepth(), 0u);
    }

    TEST_F(UIDocumentPreviewTest, EveryRenderShowsTheVariablesOfTheMoment) {
        UIDocumentPreview preview = MakePreview("vars.ui.xml", kScreenXml);
        CoreManager::GetUIVars().Set("previewTest.fill"_intern, "0.5");
        ASSERT_NE(Render(preview), nullptr);
        ExpectRect(FindFill(*_renderer, kFill), 16.0f, 300.0f, kBarWidth * 0.5f, 20.0f);

        CoreManager::GetUIVars().Set("previewTest.fill"_intern, "1");
        ASSERT_NE(Render(preview), nullptr);
        ExpectRect(FindFill(*_renderer, kFill), 16.0f, 300.0f, kBarWidth, 20.0f);
        EXPECT_EQ(preview.GetReadCount(), 1u);
    }

    TEST_F(UIDocumentPreviewTest, NothingOfTheScreenTakesInput) {
        UIDocumentPreview preview = MakePreview("input.ui.xml", kScreenXml);
        ASSERT_NE(Render(preview), nullptr);
        const Optional<Rect> button = FindFill(*_renderer, kButton);
        ASSERT_TRUE(button.has_value());

        const float x = button->x + button->w * 0.5f;
        const float y = button->y + button->h * 0.5f;
        EXPECT_FALSE(CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true)));
        EXPECT_FALSE(CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false)));
    }

    TEST_F(UIDocumentPreviewTest, ADocumentThatDoesNotLoadIsAProblemUntilItIsReadAgain) {
        const String path = Write("broken.ui.xml", "<ui><elements>");
        UIDocumentPreview preview(PoolString::Intern(path));

        EXPECT_EQ(Render(preview), nullptr);
        EXPECT_EQ(Render(preview), nullptr);
        EXPECT_TRUE(Contains(preview.GetProblem(), kLoadFailure));
        EXPECT_EQ(preview.GetReadCount(), 1u);
        EXPECT_EQ(_targets.asked, 0);

        Write("broken.ui.xml", kOtherXml);
        CoreManager::GetResourceManager().Evict(StringView(path.data(), path.size()));
        preview.Reload();
        EXPECT_NE(Render(preview), nullptr);
        EXPECT_TRUE(preview.GetProblem().empty());
        EXPECT_TRUE(FindFill(*_renderer, kOther).has_value());
    }

    TEST_F(UIDocumentPreviewTest, ADocumentWithErrorsShowsWhatCouldBeRead) {
        UIDocumentPreview preview = MakePreview("errors.ui.xml", R"(<ui><elements>
  <element type="NoSuchElement"/>
  <element type="UIElement" anchor="TopLeft" x="0" y="0" width="10" height="10" color="10,250,250,255"/>
</elements></ui>)");

        EXPECT_NE(Render(preview), nullptr);
        EXPECT_TRUE(Contains(preview.GetProblem(), "read with errors"));
        EXPECT_TRUE(FindFill(*_renderer, kOther).has_value());
    }

    TEST_F(UIDocumentPreviewTest, AChangedStyleSheetOfAnHtmlScreenShowsAfterAReload) {
        Write("styled.css", "#Box { width: 8px; height: 8px; background: #112233; }");
        const String path = Write("styled.ui.html", R"(<link rel="stylesheet" href="styled.css"><div id="Box"></div>)");
        UIDocumentPreview preview(PoolString::Intern(path));
        ASSERT_NE(Render(preview), nullptr);
        EXPECT_TRUE(FindFill(*_renderer, kFromSheet).has_value());

        Write("styled.css", "#Box { width: 8px; height: 8px; background: #445566; }");
        CoreManager::GetResourceManager().Evict(StringView(path.data(), path.size()));
        preview.Reload();
        ASSERT_NE(Render(preview), nullptr);
        EXPECT_TRUE(FindFill(*_renderer, kFromNewSheet).has_value());
    }

    TEST_F(UIDocumentPreviewTest, ATargetThatCannotBeMadeIsNotAskedForInEveryFrame) {
        UIDocumentPreview preview = MakePreview("refused.ui.xml", kScreenXml);
        _renderer->refuses = true;

        EXPECT_EQ(Render(preview), nullptr);
        EXPECT_EQ(Render(preview), nullptr);
        EXPECT_EQ(_targets.asked, 1);
        EXPECT_EQ(_renderer->passes, 0);
        EXPECT_TRUE(_renderer->calls.empty()) << "nothing goes to the back buffer instead";
    }

    /// The window of a UI document over a renderer with render targets
    class UIDocumentAssetInspectorTest : public AssetViewTest {
    protected:
        static constexpr float kLargeWindow = 1600.0f;  // both sides: more than the screen needs
        static constexpr uint32_t kQuadIndices = 6;

        void SetUp() override {
            AssetViewTest::SetUp();
            WriteFile(_dir / kListed, "<ui/>");   // listed here; what it holds comes from the cache
            WriteFile(_dir / kUnknown, "<ui/>");  // listed here and unknown to the engine, so it does not load
            _renderer = New<TargetRenderer>(_targets);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            Cache(kListed, LoadDocument("screen.ui.xml", kScreenXml));
        }

        void TearDown() override {
            AssetViewTest::TearDown();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().Evict(kUnknown);
        }

        IntrusivePtr<UIDocument> LoadDocument(const char* name, const char* content) {
            const Path file = _dir / name;
            WriteFile(file, content);
            IntrusivePtr<UIDocument> document = CoreManager::GetResourceManager().Load<UIDocument>(file.View()).GetPtr();
            CoreManager::GetResourceManager().Evict(file.View());
            return document;
        }

        const UIDocumentPreview& Preview() {
            AssetInspectorWindow& window = Require(_widget->GetHost().Find(kListed));
            EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(UIDocumentAssetInspector::kId).ToStringView());
            return static_cast<UIDocumentAssetInspector*>(window.inspector.get())->GetPreview();
        }

        /// A frame with the calls of the one before it forgotten
        void FreshFrame() {
            _renderer->ClearCalls();
            Frame();
        }

        /// The box of the picture of a target in the draw data of the frame drawn last
        Optional<Rect> ShownPicture() const {
            for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists) {
                for (const ImDrawCmd& command : list->CmdBuffer) {
                    if (command.TexRef._TexData != nullptr || command.ElemCount != kQuadIndices) {
                        continue;
                    }
                    const ImDrawIdx* const indices = list->IdxBuffer.Data + command.IdxOffset;
                    ImVec2 min = list->VtxBuffer[command.VtxOffset + indices[0]].pos;
                    ImVec2 max = min;
                    for (uint32_t i = 1; i < kQuadIndices; ++i) {
                        const ImVec2 corner = list->VtxBuffer[command.VtxOffset + indices[i]].pos;
                        min = ImVec2(std::min(min.x, corner.x), std::min(min.y, corner.y));
                        max = ImVec2(std::max(max.x, corner.x), std::max(max.y, corner.y));
                    }
                    return Rect{min.x, min.y, max.x - min.x, max.y - min.y};
                }
            }
            return std::nullopt;
        }

        TargetTally _targets;
        IntrusivePtr<TargetRenderer> _renderer;
    };

    TEST_F(UIDocumentAssetInspectorTest, TheWindowShowsTheScreenFittedAndNeverAboveItsSize) {
        const AssetInspectorWindow& window = Open(kListed);
        Preview();
        FreshFrame();
        EXPECT_TRUE(FindFill(*_renderer, kPanel).has_value()) << "the screen is drawn in every frame the window shows";
        Optional<Rect> picture = ShownPicture();
        ASSERT_TRUE(picture.has_value());
        EXPECT_LT(picture->w, kViewWidth);
        EXPECT_NEAR(picture->w / picture->h, 1280.0f / 720.0f, 0.01f);

        ImGui::SetWindowSize(window.title.c_str(), ImVec2(kLargeWindow, kLargeWindow));
        Settle();
        picture = ShownPicture();
        ASSERT_TRUE(picture.has_value());
        EXPECT_NEAR(picture->w, 1280.0f, kTolerance);
        EXPECT_NEAR(picture->h, 720.0f, kTolerance);
    }

    TEST_F(UIDocumentAssetInspectorTest, PortraitShowsTheOtherShapeAndFreesTheTargetInALaterFrame) {
        Open(kListed);
        Click(kListed, "Portrait");

        EXPECT_TRUE(Preview().IsPortrait());
        EXPECT_EQ(_targets.alive, 1);
        FreshFrame();
        ExpectRect(FindFill(*_renderer, kPanel), 36.0f, 16.0f, 648.0f, 96.0f);
        const Optional<Rect> picture = ShownPicture();
        ASSERT_TRUE(picture.has_value());
        EXPECT_NEAR(picture->w / picture->h, 720.0f / 1280.0f, 0.01f);

        Close(kListed);
        EXPECT_EQ(_targets.alive, 0);
        EXPECT_EQ(_targets.releasedInTheFrameThatShowedIt, 0);
    }

    TEST_F(UIDocumentAssetInspectorTest, AWindowThatDoesNotShowRendersNothing) {
        const AssetInspectorWindow& window = Open(kListed);
        ImGui::SetWindowCollapsed(window.title.c_str(), true);
        Settle();
        const int passes = _renderer->passes;

        Settle();

        EXPECT_EQ(_renderer->passes, passes);
        ImGui::SetWindowCollapsed(window.title.c_str(), false);
        Settle();
        EXPECT_GT(_renderer->passes, passes);
    }

    TEST_F(UIDocumentAssetInspectorTest, AChangeOfTheFileShowsTheNewScreen) {
        Open(kListed);
        _replacement = LoadDocument("other.ui.xml", kOtherXml);

        ChangeFiles();
        FreshFrame();

        EXPECT_TRUE(FindFill(*_renderer, kOther).has_value());
        EXPECT_FALSE(FindFill(*_renderer, kPanel).has_value());
        EXPECT_EQ(Preview().GetReadCount(), 2u);
        EXPECT_EQ(_targets.asked, 1) << "the target of the same shape stays";
    }

    TEST_F(UIDocumentAssetInspectorTest, ADocumentThatDoesNotLoadIsALine) {
        Open(kUnknown);

        EXPECT_TRUE(Shows(kLoadFailure));
        EXPECT_EQ(_targets.asked, 0);
    }

    TEST_F(UIDocumentAssetInspectorTest, ARendererWithoutTargetsIsALineAndNoRendererDrawsNothing) {
        _renderer->refuses = true;
        Open(kListed);
        EXPECT_TRUE(Shows(kNoTargetLine));

        CoreManager::GetRendererManager().SetRenderer({});
        Settle();
        EXPECT_FALSE(Shows(kNoTargetLine));
        EXPECT_TRUE(Shows("Portrait"));
    }

    TEST_F(UIDocumentAssetInspectorTest, SteadyFramesReadMakeAndAllocateNothing) {
        Open(kListed);
        for (int i = 0; i < kSteadyFrames; ++i) {
            FreshFrame();
        }
        const int asked = _targets.asked;
        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                FreshFrame();
            }
        });
        EXPECT_EQ(Preview().GetReadCount(), 1u);
        EXPECT_EQ(_targets.asked, asked);
    }

}  // namespace BECore::Tests
