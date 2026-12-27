// `viewport_screenshot` over a ControlService and the Viewport's capture slot, played by the test as the widget plays it: the call asks, the scene pass takes the request and the
// renderer answers at the present, and the frame's end completes the call. The widget's own part, with its ImGui frame, is in ViewportCaptureTest.

#include <BECore/Control/ControlService.h>
#include <BECore/DecodePng.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Utils/Base64.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportControl.h>
#include <Widgets/Viewport/ViewportSheet.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        PixelBuffer Image(uint32_t width, uint32_t height, uint8_t alpha) {
            PixelBuffer image{width, height, {}};
            image.rgba.resize(static_cast<size_t>(width) * height * 4);
            for (size_t i = 0; i < image.rgba.size(); ++i) {
                image.rgba[i] = i % 4 == 3 ? alpha : static_cast<uint8_t>(i * 7 % 251);
            }
            return image;
        }

    }  // namespace

    class ViewportControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            RegisterViewportControl(_service, _slot);
        }

        void TearDown() override {
            UnregisterViewportControl(_service);
        }

        /// Posts the call and runs the main-thread side: a deferred call has no answer yet
        void Post(StringView params = {}) {
            _reply = ControlReply();
            _service.Post(MakeRequestText(1, "viewport_screenshot", params), [this](const String& text) { _reply = ControlReply(StringView(text)); });
            _service.Drain();
        }

        /// The Viewport's scene pass takes the request, the renderer answers it with @p result at the present, and the frame ends
        void PassAnswers(CaptureResult result) {
            CaptureCallback onImage = _slot.Take();
            ASSERT_TRUE(static_cast<bool>(onImage));
            onImage(std::move(result));
            _service.EndFrame();
        }

        ControlService _service;
        ViewportCaptureSlot _slot;
        ControlReply _reply;
    };

    TEST_F(ViewportControlTest, TheCallWaitsForTheFramesPassAndAnswersTheTargetAsAnOpaquePng) {
        Post();
        EXPECT_TRUE(_slot.IsWaiting());
        EXPECT_FALSE(_reply.IsOk()) << "the call is deferred";

        ASSERT_NO_FATAL_FAILURE(PassAnswers(Image(6, 4, 17)));

        ASSERT_TRUE(_reply.IsOk()) << _reply.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(_reply.Result(), "width"), 6);
        EXPECT_EQ(IntOf(_reply.Result(), "height"), 4);
        Vector<uint8_t> png;
        ASSERT_TRUE(Base64Decode(StringOf(_reply.Result(), "png_base64"), png));
        const PixelBuffer decoded = DecodePng(png);
        ASSERT_EQ(decoded.rgba.size(), 6u * 4u * 4u);
        PixelBuffer expected = Image(6, 4, 255);
        EXPECT_EQ(decoded.rgba, expected.rgba) << "the colours are the target's and the alpha it collected from blending is dropped";
        EXPECT_FALSE(_slot.IsWaiting());
    }

    TEST_F(ViewportControlTest, MaxSizeShrinksTheLongerSideAndKeepsTheProportions) {
        Post(R"({"maxSize":32})");

        ASSERT_NO_FATAL_FAILURE(PassAnswers(Image(128, 64, 255)));

        ASSERT_TRUE(_reply.IsOk()) << _reply.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(_reply.Result(), "width"), 32);
        EXPECT_EQ(IntOf(_reply.Result(), "height"), 16);
    }

    TEST_F(ViewportControlTest, AMaxSizeOutsideItsRangeIsRefusedAndAsksForNothing) {
        for (const StringView params : {R"({"maxSize":15})", R"({"maxSize":4097})", R"({"maxSize":"big"})", R"({"maxSize":64.5})", R"({"maxSize":null})"}) {
            Post(params);

            EXPECT_EQ(_reply.ErrorCode(), "invalid_params") << params.data();
            EXPECT_FALSE(_slot.IsWaiting());
        }
    }

    TEST_F(ViewportControlTest, AViewportThatTookNoPassIsNotShown) {
        Post();

        _slot.Refuse("the Viewport is closed");
        _service.EndFrame();

        EXPECT_EQ(_reply.ErrorCode(), "viewport_not_shown");
        EXPECT_NE(_reply.ErrorMessage().find("the Viewport is closed"), String::npos);
        EXPECT_FALSE(_slot.IsWaiting());
    }

    TEST_F(ViewportControlTest, ARendererThatCannotReadTheTargetBackAnswersWithItsOwnText) {
        Post();

        ASSERT_NO_FATAL_FAILURE(PassAnswers(std::unexpected(String("this backend cannot read a target"))));

        EXPECT_EQ(_reply.ErrorCode(), "capture_failed");
        EXPECT_EQ(_reply.ErrorMessage(), "this backend cannot read a target");
    }

    TEST_F(ViewportControlTest, AFrameThatEndsBeforeAnyPassIsACaptureFailureAndNotAHang) {
        Post();

        _service.EndFrame();

        EXPECT_EQ(_reply.ErrorCode(), "capture_failed");
    }

    TEST_F(ViewportControlTest, WhileAnotherCaptureWaitsTheCallIsBusyAndTheHeldOneStays) {
        bool refused = false;
        ASSERT_TRUE(_slot.Request([](CaptureResult) {}, [&refused](StringView) { refused = true; }));

        Post();

        EXPECT_EQ(_reply.ErrorCode(), "capture_busy");
        EXPECT_FALSE(refused);
        EXPECT_TRUE(_slot.IsWaiting());
    }

    TEST_F(ViewportControlTest, ASlotHoldsOneRequestAndTellsItsOwnerOnlyOfARefusal) {
        int images = 0;
        int refusals = 0;
        ASSERT_TRUE(_slot.Request([&images](CaptureResult) { ++images; }, [&refusals](StringView) { ++refusals; }));
        EXPECT_FALSE(_slot.Request([](CaptureResult) {}, [](StringView) {}));

        CaptureCallback onImage = _slot.Take();
        _slot.Refuse("too late");
        ASSERT_TRUE(static_cast<bool>(onImage));
        onImage(Image(1, 1, 255));

        EXPECT_EQ(images, 1);
        EXPECT_EQ(refusals, 0) << "a request the pass took is no longer the slot's to refuse";
        EXPECT_FALSE(_slot.IsWaiting());
        EXPECT_FALSE(static_cast<bool>(_slot.Take()));
    }

    TEST_F(ViewportControlTest, AStripStepsAPausedAppBetweenItsPicturesAndLeavesItPaused) {
        PlayPause pause;
        pause.SetPaused(true);
        _service.SetPause(&pause);
        _service.SetManualClock(true);
        Post(R"({"frames":3,"every":4})");

        for (int picture = 0; picture < 3; ++picture) {
            int framesWaited = 0;
            while (!_slot.IsWaiting() && framesWaited < 100) {
                _service.EndFrame();
                ++framesWaited;
            }
            EXPECT_EQ(framesWaited, picture == 0 ? 0 : 4) << picture;
            ASSERT_NO_FATAL_FAILURE(PassAnswers(Image(2, 2, 255)));
        }

        ASSERT_TRUE(_reply.IsOk()) << _reply.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(_reply.Result(), "frames"), 3);
        EXPECT_EQ(IntOf(_reply.Result(), "columns"), 3);
        EXPECT_EQ(IntOf(_reply.Result(), "every"), 4);
        EXPECT_EQ(IntOf(_reply.Result(), "width"), 6);
        EXPECT_EQ(IntOf(_reply.Result(), "height"), 2);
        EXPECT_TRUE(pause.IsPaused());
        _service.SetPause(nullptr);
    }

    TEST_F(ViewportControlTest, AStripOfARunningAppCountsTheFrameThatTakesThePicture) {
        Post(R"({"frames":2,"every":3})");

        ASSERT_NO_FATAL_FAILURE(PassAnswers(Image(2, 2, 255)));
        int framesWaited = 0;
        while (!_slot.IsWaiting() && framesWaited < 100) {
            _service.EndFrame();
            ++framesWaited;
        }

        EXPECT_EQ(framesWaited, 2);
    }

    TEST_F(ViewportControlTest, APictureRefusedHalfWayEndsTheStripWithItsReason) {
        Post(R"({"frames":2,"every":1})");
        ASSERT_NO_FATAL_FAILURE(PassAnswers(Image(2, 2, 255)));

        ASSERT_TRUE(_slot.IsWaiting());
        _slot.Refuse("the Viewport is closed");
        _service.EndFrame();

        EXPECT_EQ(_reply.ErrorCode(), "viewport_not_shown");
    }

    TEST_F(ViewportControlTest, AStripOfEditedScenesIsNotPlaying) {
        CoreManager::GetPlaySession().BeginEditing();

        Post(R"({"frames":2})");

        EXPECT_EQ(_reply.ErrorCode(), "not_playing");
        EXPECT_FALSE(_slot.IsWaiting());
        CoreManager::GetPlaySession().Reset();
    }

    TEST_F(ViewportControlTest, AStripOutsideItsRangesIsRefusedAndAsksForNothing) {
        for (const StringView params : {R"({"frames":1})", R"({"frames":17})", R"({"frames":2,"every":0})", R"({"frames":2,"every":121})", R"({"frames":16,"every":41})", R"({"every":3})"}) {
            Post(params);

            EXPECT_EQ(_reply.ErrorCode(), "invalid_params") << params.data();
            EXPECT_FALSE(_slot.IsWaiting()) << params.data();
        }
    }

}  // namespace BECore::Tests
