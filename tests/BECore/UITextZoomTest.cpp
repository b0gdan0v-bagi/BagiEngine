#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/UI/UITextPainter.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // The UI's text on a canvas that a camera magnifies (Text/CLAUDE.md, "Sizes and pixels")

    class UITextZoomTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetFontAtlasLibrary().Clear();
            _renderer = New<RecordingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void TearDown() override {
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetFontAtlasLibrary().Clear();
        }

        /// A canvas fitted by a factor that no float holds exactly, under a camera of @p zoom
        void SetZoom(float zoom) {
            const ViewTransform fit{1080.0f / 700.0f};
            _renderer->SetViewTransform(fit.Compose(ViewTransform::Camera(0.0f, 0.0f, zoom, 0.0f, 0.0f)));
        }

        void Draw(UITextPainter& painter, const UITextParams& params, const Rect& area) {
            _renderer->ClearCalls();
            painter.Draw(*_renderer, params, area, Color{255, 255, 255, 255}, Color{255, 255, 255, 255});
        }

        static UITextParams Params(StringView text) {
            UITextParams params;
            params.text = text;
            params.fontSize = 19.0f;
            return params;
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        const Rect _area{0.0f, 0.0f, 200.0f, 80.0f};
    };

    TEST_F(UITextZoomTest, AZoomInsideAStepLaysNothingOutAgain) {
        UITextPainter painter;
        SetZoom(1.01f);
        Draw(painter, Params("Score"), _area);
        const uint32_t layouts = painter.GetLayoutCount();

        for (const float zoom : {1.03f, 1.07f, 1.11f, 1.15f, 1.18f}) {
            SetZoom(zoom);
            Draw(painter, Params("Score"), _area);
        }

        EXPECT_EQ(painter.GetLayoutCount(), layouts);
        EXPECT_EQ(CoreManager::GetFontAtlasLibrary().GetAtlasCount(), 1u);
    }

    TEST_F(UITextZoomTest, ATypedTextIsDrawnAtTheViewsOwnScale) {
        UITextPainter painter;
        UITextParams params = Params("Score");
        params.literal = true;  // a text field places its caret by its own measure at that scale
        SetZoom(1.07f);

        Draw(painter, params, _area);

        ASSERT_FALSE(_renderer->calls.empty());
        for (const DrawCall& call : _renderer->calls) {
            EXPECT_FLOAT_EQ(call.rect.w, call.source->w);
        }
    }

    TEST_F(UITextZoomTest, ABoxSizedByMeasureHoldsTheWholeTextAtAnyZoom) {
        constexpr float kMaxWidth = 120.0f;
        const UITextParams params = Params("A tooltip that wraps onto several lines of its plate");
        for (const float zoom : {1.07f, 1.3f, 1.75f, 2.9f}) {
            UITextPainter painter;
            SetZoom(zoom);
            const Vec2 size = painter.Measure(params, kMaxWidth, _renderer->GetViewTransform().scale);

            Draw(painter, params, {0.0f, 0.0f, kMaxWidth, size.y});

            EXPECT_FALSE(painter.GetLastLayout().truncated) << "zoom " << zoom;
            EXPECT_FALSE(painter.GetLastLayout().overflowed) << "zoom " << zoom;
        }
    }

}  // namespace BECore::Tests
