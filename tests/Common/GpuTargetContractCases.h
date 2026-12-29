#pragma once

// The rules of the target and capture calls of IRenderer that every backend with a GPU device follows, for a backend started without a window
// with a back buffer of GpuPass::kWidth x GpuPass::kHeight

#include <BECore/Math/Color.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/GpuCaptureCases.h>
#include <Common/GpuPassCases.h>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuTargetContract {

    using GpuCapture::Into;
    using GpuCapture::IsError;
    using GpuPass::kBackground;
    using GpuPass::kGreen;
    using GpuPass::kGrey;
    using GpuPass::kHeight;
    using GpuPass::kOrange;
    using GpuPass::kPurple;
    using GpuPass::kTargetHeight;
    using GpuPass::kTargetWidth;
    using GpuPass::kWidth;

    /// A target no backend has made
    class ForeignTarget final : public IRenderTarget {
    public:
        uint32_t GetWidth() const override {
            return 8;
        }
        uint32_t GetHeight() const override {
            return 8;
        }
        ColorFormat GetColorFormat() const override {
            return ColorFormat::Output;
        }
        void* GetImGuiTextureId() const override {
            return nullptr;
        }
    };

    /// What @p target holds after a frame that draws nothing
    inline PixelBuffer ReadWrittenTarget(IRenderer& renderer, const IntrusivePtr<IRenderTarget>& target) {
        Optional<CaptureResult> answer;
        renderer.BeginFrame(kBackground);
        renderer.RequestTargetCapture(target, Into(answer));
        renderer.Present();
        renderer.WaitIdle();
        if (!answer || !answer->has_value()) {
            ADD_FAILURE() << "the target was not captured";
            return {};
        }
        return std::move(answer->value());
    }

    inline void ExpectACallWithNoLiveTargetToBindNothing(IRenderer& renderer) {
        const IntrusivePtr<ForeignTarget> foreign = New<ForeignTarget>();

        const PixelBuffer back = CaptureFrame(renderer, kBackground, [&] {
            renderer.SetRenderTarget(nullptr);
            renderer.SetRenderTarget(foreign.Get());
            EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kWidth));
            renderer.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kGreen);
            renderer.UnsetRenderTarget();
        });
        ExpectPixel(back, 4, 4, kGreen);

        Optional<CaptureResult> answer;
        renderer.RequestTargetCapture(foreign, Into(answer));
        EXPECT_TRUE(IsError(answer));
    }

    inline void ExpectATargetOfAnotherFormatToBeNeitherBoundNorCaptured(IRenderer& renderer) {
        const IntrusivePtr<IRenderTarget> target = renderer.CreateColorTarget(kTargetWidth, kTargetHeight, ColorFormat::Rgba16Float);
        ASSERT_TRUE(target);
        Optional<CaptureResult> pending;
        Optional<CaptureResult> refused;

        renderer.BeginFrame(kBackground);
        renderer.RequestCapture(Into(pending));
        renderer.RequestTargetCapture(target, Into(refused));
        EXPECT_TRUE(IsError(refused)) << "the refusal waits for no frame";
        EXPECT_FALSE(pending.has_value()) << "a refused request replaces nothing";
        renderer.SetRenderTarget(target.Get());
        EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kWidth));
        renderer.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kGreen);
        renderer.UnsetRenderTarget();
        renderer.Present();
        renderer.WaitIdle();

        ASSERT_TRUE(pending.has_value() && pending->has_value());
        ExpectPixel(**pending, 4, 4, kGreen);
    }

    inline void ExpectATargetToBeBoundOverAnotherAndAfterADraw(IRenderer& renderer) {
        const IntrusivePtr<IRenderTarget> first = renderer.CreateRenderTarget(kWidth, kHeight);
        const IntrusivePtr<IRenderTarget> second = renderer.CreateRenderTarget(kTargetWidth, kTargetHeight);
        ASSERT_TRUE(first && second);

        const PixelBuffer back = CaptureFrame(renderer, kBackground, [&] {
            renderer.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
            renderer.Clear(kPurple);
            renderer.SetRenderTarget(first.Get());
            renderer.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kGreen);
            renderer.Clear(kGrey);
            renderer.SetRenderTarget(second.Get());
            EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kTargetWidth));
            EXPECT_EQ(renderer.GetOutputHeight(), static_cast<float>(kTargetHeight));
            renderer.DrawFilledRect(8.0f, 0.0f, 8.0f, 8.0f, kOrange);
            renderer.UnsetRenderTarget();
            renderer.DrawFilledRect(16.0f, 0.0f, 8.0f, 8.0f, kGreen);
        });
        ExpectPixel(back, 4, 4, kOrange);
        ExpectPixel(back, 12, 4, kBackground);
        ExpectPixel(back, 20, 4, kGreen);

        const PixelBuffer ofFirst = ReadWrittenTarget(renderer, first);
        ExpectPixel(ofFirst, 4, 4, kGreen);
        ExpectPixel(ofFirst, 12, 4, kPurple);
        const PixelBuffer ofSecond = ReadWrittenTarget(renderer, second);
        ExpectPixel(ofSecond, 4, 4, kGrey);
        ExpectPixel(ofSecond, 12, 4, kOrange);
    }

    /// Takes a renderer that has started and drawn no frame, and destroys it
    inline void ExpectTheOutputToHaveASizeFromTheStartToDestroy(IRenderer& renderer) {
        EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kWidth));
        EXPECT_EQ(renderer.GetOutputHeight(), static_cast<float>(kHeight));

        renderer.Destroy();
        EXPECT_EQ(renderer.GetOutputWidth(), 0.0f);
        EXPECT_EQ(renderer.GetOutputHeight(), 0.0f);
    }

    /// Destroys @p renderer: an empty callback is also safe for a request the renderer refuses
    inline void ExpectAnEmptyCallbackToDropThePendingRequest(IRenderer& renderer) {
        Optional<CaptureResult> pending;

        renderer.BeginFrame(kBackground);
        renderer.RequestCapture(Into(pending));
        renderer.RequestCapture({});
        EXPECT_TRUE(IsError(pending));
        renderer.Present();
        renderer.WaitIdle();

        renderer.Destroy();
        renderer.RequestCapture({});
        renderer.RequestTargetCapture({}, {});
    }

}  // namespace BECore::Tests::GpuTargetContract
