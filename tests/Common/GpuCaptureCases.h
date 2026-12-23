#pragma once

// The cases of IRenderer::RequestTargetCapture() on a GPU backend, called by the tests of each: every case takes a started backend with a
// back buffer of GpuPass::kWidth x kHeight and releases its targets itself. A backend that answers frames later answers while a case waits
// for its GPU.

#include <BECore/Math/Color.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/GpuPassCases.h>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuCapture {

    using GpuPass::kBackground;
    using GpuPass::kGreen;
    using GpuPass::kHeight;
    using GpuPass::kOrange;
    using GpuPass::kWidth;

    /// A request whose answer lands in @p answer
    inline CaptureCallback Into(Optional<CaptureResult>& answer) {
        return [&answer](CaptureResult result) { answer = std::move(result); };
    }

    inline bool IsError(const Optional<CaptureResult>& answer) {
        return answer.has_value() && !answer->has_value();
    }

    /// Targets smaller and larger than the back buffer, each captured in the frame that draws it, after its owner has let it go
    inline void ExpectATargetCaptureToHoldTheTargetAtItsOwnSize(IRenderer& renderer) {
        const Color translucent{40, 80, 120, 128};
        for (const auto& [width, height] : {Pair<uint32_t, uint32_t>{kWidth / 2, kHeight / 4}, {kWidth * 3, kHeight * 2}}) {
            SCOPED_TRACE(::testing::Message() << "a target of " << width << " x " << height);
            IntrusivePtr<IRenderTarget> target = renderer.CreateRenderTarget(width, height);
            ASSERT_TRUE(target);
            Optional<CaptureResult> answer;

            renderer.BeginFrame(kBackground);
            renderer.RequestTargetCapture(target, Into(answer));
            renderer.Clear(translucent);
            renderer.SetRenderTarget(target.Get());
            renderer.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);  // after the request: the picture is the one at the present
            renderer.UnsetRenderTarget();
            renderer.DrawFilledRect(0.0f, 0.0f, static_cast<float>(kWidth), static_cast<float>(kHeight), kGreen);
            target = {};
            EXPECT_FALSE(answer.has_value());
            renderer.Present();
            renderer.WaitIdle();

            ASSERT_TRUE(answer.has_value());
            ASSERT_TRUE(answer->has_value()) << answer->error().c_str();
            const PixelBuffer& image = **answer;
            EXPECT_EQ(image.width, width);
            EXPECT_EQ(image.height, height);
            EXPECT_EQ(image.rgba.size(), size_t{width} * height * kPixelChannels);
            ExpectPixel(image, 4, 4, kOrange);
            ExpectPixel(image, width - 1, height - 1, translucent);

            // The back buffer is read back at its own size afterwards
            const PixelBuffer back = CaptureFrame(renderer, kBackground, [] {});
            EXPECT_EQ(back.width, kWidth);
            EXPECT_EQ(back.height, kHeight);
            ExpectPixel(back, kWidth - 1, kHeight - 1, kBackground);
        }
    }

    inline void ExpectATargetAndABackBufferRequestToReplaceEachOther(IRenderer& renderer) {
        const IntrusivePtr<IRenderTarget> target = renderer.CreateRenderTarget(kWidth / 2, kHeight / 2);
        ASSERT_TRUE(target);
        const auto drawTarget = [&renderer, &target] {
            renderer.Clear(kOrange);
            renderer.SetRenderTarget(target.Get());
            renderer.UnsetRenderTarget();
        };
        Optional<CaptureResult> ofTarget;
        Optional<CaptureResult> ofBackBuffer;

        renderer.BeginFrame(kBackground);
        drawTarget();
        renderer.RequestTargetCapture(target, Into(ofTarget));
        renderer.RequestCapture(Into(ofBackBuffer));
        EXPECT_TRUE(IsError(ofTarget));
        renderer.Present();
        renderer.WaitIdle();
        ASSERT_TRUE(ofBackBuffer.has_value() && ofBackBuffer->has_value());
        EXPECT_EQ((*ofBackBuffer)->width, kWidth);
        ExpectPixel(**ofBackBuffer, 4, 4, kBackground);

        ofBackBuffer.reset();
        ofTarget.reset();
        renderer.BeginFrame(kBackground);
        drawTarget();
        renderer.RequestCapture(Into(ofBackBuffer));
        renderer.RequestTargetCapture(target, Into(ofTarget));
        EXPECT_TRUE(IsError(ofBackBuffer));
        renderer.Present();
        renderer.WaitIdle();
        ASSERT_TRUE(ofTarget.has_value() && ofTarget->has_value());
        EXPECT_EQ((*ofTarget)->width, kWidth / 2);
        ExpectPixel(**ofTarget, 4, 4, kOrange);
    }

    inline void ExpectATargetThatCannotBeReadToBeAnError(IRenderer& renderer) {
        const IntrusivePtr<IRenderTarget> unwritten = renderer.CreateRenderTarget(kWidth, kHeight);
        ASSERT_TRUE(unwritten);
        Optional<CaptureResult> pending;
        Optional<CaptureResult> none;

        renderer.RequestTargetCapture(unwritten, Into(pending));
        renderer.Present();  // no frame, as a skipped one: the request stays
        renderer.WaitIdle();
        EXPECT_FALSE(pending.has_value());
        renderer.RequestTargetCapture({}, Into(none));
        EXPECT_TRUE(IsError(none));
        EXPECT_FALSE(pending.has_value()) << "a refused request replaces nothing";

        renderer.BeginFrame(kBackground);
        renderer.Present();
        renderer.WaitIdle();
        EXPECT_TRUE(IsError(pending));
    }

    /// Destroys @p renderer in the middle of a frame, with the request holding the last reference to its target
    inline void ExpectDestroyToAnswerAPendingTargetCapture(IRenderer& renderer) {
        IntrusivePtr<IRenderTarget> target = renderer.CreateRenderTarget(kWidth, kHeight);
        ASSERT_TRUE(target);
        Optional<CaptureResult> answer;

        renderer.BeginFrame(kBackground);
        renderer.SetRenderTarget(target.Get());
        renderer.UnsetRenderTarget();
        renderer.RequestTargetCapture(std::move(target), Into(answer));
        EXPECT_FALSE(answer.has_value());
        renderer.Destroy();

        EXPECT_TRUE(IsError(answer));
    }

}  // namespace BECore::Tests::GpuCapture
