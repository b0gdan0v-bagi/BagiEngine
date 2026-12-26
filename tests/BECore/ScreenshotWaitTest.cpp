// `screenshot` and `viewport_screenshot` with a renderer that answers a capture frames after its present, as WebGPU does in a browser: the call waits for the answer, within the
// renderer's own bound. The renderers that answer at the present are in SDLCaptureTest and ViewportControlTest.

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kDelayFrames = 3;

        class LateRenderer : public RecordingRenderer {
        public:
            void RequestCapture(CaptureCallback callback) override {
                pending = std::move(callback);
            }
            uint32_t GetMaxCaptureDelayFrames() const override {
                return kDelayFrames;
            }

            void Answer() {
                PixelBuffer image{4, 2, {}};
                image.rgba.resize(size_t{4} * 2 * 4, 255);
                pending(std::move(image));
            }

            CaptureCallback pending;
        };

    }  // namespace

    class ScreenshotWaitTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _previousRenderer = CoreManager::GetRenderer();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            RegisterScreenshotControl(_service);
            RegisterViewportControl(_service, _slot);
        }

        void TearDown() override {
            UnregisterViewportControl(_service);
            CoreManager::GetRendererManager().SetRenderer(_previousRenderer);
        }

        void Post(StringView method) {
            _service.Post(MakeRequestText(1, method), [this](const String& text) { _replies.emplace_back(StringView(text)); });
            _service.Drain();
        }

        void EndFrames(uint32_t count) {
            for (uint32_t frame = 0; frame < count; ++frame) {
                _service.EndFrame();
            }
        }

        ControlService _service;
        ViewportCaptureSlot _slot;
        IntrusivePtr<LateRenderer> _renderer = New<LateRenderer>();
        IntrusivePtr<IRenderer> _previousRenderer;
        Vector<ControlReply> _replies;
    };

    TEST_F(ScreenshotWaitTest, ACaptureAnsweredTwoFramesLateIsStillAScreenshot) {
        Post("screenshot");

        EndFrames(2);
        EXPECT_TRUE(_replies.empty());
        _renderer->Answer();
        EndFrames(1);

        ASSERT_EQ(_replies.size(), 1u);
        EXPECT_EQ(IntOf(_replies[0].Result(), "width").value_or(0), 4);
    }

    TEST_F(ScreenshotWaitTest, ARendererThatNeverAnswersFailsTheCallAfterItsDelay) {
        Post("screenshot");

        EndFrames(kDelayFrames);
        EXPECT_TRUE(_replies.empty());
        EndFrames(1);

        ASSERT_EQ(_replies.size(), 1u);
        EXPECT_EQ(_replies[0].ErrorCode(), "capture_failed");
    }

    TEST_F(ScreenshotWaitTest, TheViewportsCaptureAnsweredTwoFramesLateIsStillAPicture) {
        Post("viewport_screenshot");
        CaptureCallback onImage = _slot.Take();
        ASSERT_TRUE(static_cast<bool>(onImage));
        _renderer->RequestCapture(std::move(onImage));

        EndFrames(2);
        EXPECT_TRUE(_replies.empty());
        _renderer->Answer();
        EndFrames(1);

        ASSERT_EQ(_replies.size(), 1u);
        EXPECT_EQ(IntOf(_replies[0].Result(), "width").value_or(0), 4);
    }

}  // namespace BECore::Tests
