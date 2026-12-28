#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuOutputState.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>
#include <utility>

// The rules every backend with a GPU device gets from GpuOutputState, those a test cannot provoke in a backend (a lost device) among them

namespace BECore::Tests {

    namespace {

        const Color kBlack{0, 0, 0, 255};
        const Color kBlue{40, 90, 200, 255};
        const Color kGreen{0, 200, 0, 255};
        const Color kRed{200, 0, 0, 255};

        class Target final : public IRenderTarget {
        public:
            explicit Target(ColorFormat format = ColorFormat::Output) : _format(format) {}

            uint32_t GetWidth() const override {
                return 4;
            }
            uint32_t GetHeight() const override {
                return 4;
            }
            ColorFormat GetColorFormat() const override {
                return _format;
            }
            void* GetImGuiTextureId() const override {
                return nullptr;
            }

        private:
            ColorFormat _format;
        };

        /// The answers one callback got: the error of each
        struct Answers {
            CaptureCallback Callback() {
                return [this](CaptureResult result) { errors.push_back(result ? String() : result.error()); };
            }

            Vector<String> errors;
        };

        size_t CountOfErrors(const LogRecorder& log, StringView text) {
            LogEvent::Flush();
            return log.Count(LogLevel::Error, {"TestBackend: ", text});
        }

    }  // namespace

    TEST(GpuOutputStateTest, AClearColorIsUsedUpByTheNextBindingEvenADroppedOne) {
        GpuOutputState state("TestBackend");
        const IntrusivePtr<Target> target = New<Target>();
        state.SetFrameColor(kBlue);

        state.SetClearColor(kRed);
        state.SetClearColor(kGreen);
        const Optional<Color> first = state.BindTarget(target.Get(), true, false);
        ASSERT_TRUE(first);
        EXPECT_PRED2(ColorsEqual, *first, kGreen);
        EXPECT_PRED2(ColorsEqual, state.GetOutputColor(), kGreen);

        // Without an open frame nothing is bound, and the colour does not wait
        state.SetClearColor(kRed);
        EXPECT_FALSE(state.BindTarget(target.Get(), false, false));
        EXPECT_PRED2(ColorsEqual, state.GetOutputColor(), kGreen) << "a dropped call changed the colour of the bound target";
        const Optional<Color> second = state.BindTarget(target.Get(), true, false);
        ASSERT_TRUE(second);
        EXPECT_PRED2(ColorsEqual, *second, kBlack);

        state.UnbindTarget(false);
        EXPECT_PRED2(ColorsEqual, state.GetOutputColor(), kBlue);
    }

    TEST(GpuOutputStateTest, ARefusedBindingLeavesWhatIsBound) {
        GpuOutputState state("TestBackend");
        const IntrusivePtr<Target> bound = New<Target>();
        const IntrusivePtr<Target> other = New<Target>();
        const IntrusivePtr<Target> floats = New<Target>(ColorFormat::Rgba16Float);
        const LogRecorder log;
        ASSERT_TRUE(state.BindTarget(bound.Get(), true, false));

        EXPECT_FALSE(state.BindTarget(nullptr, true, false));
        EXPECT_FALSE(state.BindTarget(floats.Get(), true, false));
        EXPECT_FALSE(state.BindTarget(other.Get(), false, false));
        EXPECT_FALSE(state.BindTarget(other.Get(), true, true));
        EXPECT_FALSE(state.BindTarget(other.Get(), true, true));
        EXPECT_EQ(state.GetTarget(), bound.Get());

        EXPECT_EQ(CountOfErrors(log, "got no render target"), 1u);
        EXPECT_EQ(CountOfErrors(log, "not one of another colour format"), 1u);
        EXPECT_EQ(CountOfErrors(log, "SetRenderTarget() inside a pass"), 1u) << "a mistake of every frame is said once";
    }

    TEST(GpuOutputStateTest, WhatACallerDoesEveryFrameIsSaidOnceUntilTheReset) {
        GpuOutputState state("TestBackend");
        const IntrusivePtr<Target> target = New<Target>();
        const LogRecorder log;
        for (uint32_t start = 0; start < 2; ++start) {
            for (uint32_t frame = 0; frame < 2; ++frame) {
                state.ReportDrawInGpuPass();
                ASSERT_TRUE(state.BindTarget(target.Get(), true, false));
                EXPECT_TRUE(state.IsTargetLeftBound());
                state.UnbindTarget(true);
                EXPECT_FALSE(state.IsTargetLeftBound());
            }
            state.Reset();
        }
        EXPECT_EQ(CountOfErrors(log, "a 2D draw inside a pass"), 2u);
        EXPECT_EQ(CountOfErrors(log, "Present() found a render target still bound"), 2u);
        EXPECT_EQ(CountOfErrors(log, "UnsetRenderTarget() inside a pass"), 2u);
    }

    TEST(GpuOutputStateTest, ARefusedCaptureReplacesNothingAndAnEmptyCallbackDropsThePendingOne) {
        GpuOutputState state("TestBackend");
        Answers pending;
        Answers refused;
        EXPECT_TRUE(state.RequestCapture(pending.Callback(), {}));

        EXPECT_FALSE(state.RequestCapture(refused.Callback(), "no surface"));
        EXPECT_FALSE(state.RequestTargetCapture({}, refused.Callback()));
        EXPECT_FALSE(state.RequestTargetCapture(New<Target>(ColorFormat::Rgba16Float), refused.Callback()));
        EXPECT_FALSE(state.RequestTargetCapture({}, {}));
        ASSERT_EQ(refused.errors.size(), 3u);
        EXPECT_EQ(refused.errors.front(), "no surface");
        EXPECT_TRUE(pending.errors.empty());

        // A refusal has nobody to tell, and the request is dropped all the same
        EXPECT_TRUE(state.RequestCapture({}, "no surface"));
        ASSERT_EQ(pending.errors.size(), 1u);
        EXPECT_FALSE(state.GetCapture().callback);
    }

    TEST(GpuOutputStateTest, ALostDeviceAnswersThePendingCaptureAndEveryLaterOneUntilTheReset) {
        GpuOutputState state("TestBackend");
        const IntrusivePtr<Target> target = New<Target>();
        Answers pending;
        Answers later;
        EXPECT_TRUE(state.RequestTargetCapture(target, pending.Callback()));

        state.LoseDevice("the device is lost");
        ASSERT_EQ(pending.errors.size(), 1u);
        EXPECT_EQ(pending.errors.front(), "the device is lost");
        EXPECT_FALSE(state.GetCapture().target) << "an answered request holds no target";

        EXPECT_FALSE(state.RequestCapture(later.Callback(), {}));
        EXPECT_FALSE(state.RequestTargetCapture(target, later.Callback()));
        state.LoseDevice("the device is lost");
        ASSERT_EQ(later.errors.size(), 2u);
        EXPECT_EQ(later.errors.back(), "the device is lost");

        state.Reset();
        EXPECT_TRUE(state.RequestCapture(later.Callback(), {}));
        EXPECT_EQ(later.errors.size(), 2u);
        state.Reset();
        ASSERT_EQ(later.errors.size(), 3u);
        EXPECT_NE(later.errors.back(), "the device is lost");
    }

    TEST(GpuOutputStateTest, ARestoredDeviceTakesRequestsAgain) {
        GpuOutputState state("TestBackend");
        Answers refused;
        Answers accepted;
        state.LoseDevice("the device is lost");
        EXPECT_FALSE(state.RequestCapture(refused.Callback(), {}));

        state.RestoreDevice();
        EXPECT_TRUE(state.RequestCapture(accepted.Callback(), {}));
        EXPECT_EQ(refused.errors.size(), 1u);
        EXPECT_TRUE(accepted.errors.empty()) << "the request waits for its frame";
        EXPECT_TRUE(state.GetCapture().callback);
    }

    TEST(GpuOutputStateTest, ReleasedTargetsKeepThePendingRequestForTheReset) {
        GpuOutputState state("TestBackend");
        IntrusivePtr<Target> target = New<Target>();
        Answers pending;
        ASSERT_TRUE(state.BindTarget(target.Get(), true, false));
        EXPECT_TRUE(state.RequestTargetCapture(std::move(target), pending.Callback()));

        state.ReleaseTargets();
        EXPECT_FALSE(state.GetTarget());
        EXPECT_FALSE(state.GetCapture().target);
        EXPECT_TRUE(pending.errors.empty());
        state.Reset();
        EXPECT_EQ(pending.errors.size(), 1u);
    }

}  // namespace BECore::Tests
