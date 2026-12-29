#include <BECore/Renderer/Gpu/GpuPassRecorder.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/Require.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 64;
        constexpr uint32_t kIndexCount = 3;
        constexpr uint32_t kInstanceStride = 16;
        constexpr uint32_t kConstantsBytes = 64;
        const Rect kNoPixel{8.0f, 8.0f, 0.0f, 16.0f};
        const Rect kWhole{0.0f, 0.0f, kSide, kSide};

        class ListedFaults final : public IGpuFaultSink {
        public:
            void Report(GpuFault fault, StringView reason) override {
                faults.push_back(fault);
                reasons.emplace_back(reason.data(), reason.size());
            }

            Vector<GpuFault> faults;
            Vector<String> reasons;
        };

        PipelineDesc MakeInstancedPipeline() {
            PipelineDesc desc;
            desc.instanceLayout.stride = kInstanceStride;
            desc.depthTest = false;
            desc.depthWrite = false;
            desc.depthFormat = DepthFormat::None;
            desc.frameConstantsSize = kConstantsBytes;
            return desc;
        }

        /// A recorder in an open pass with everything an instanced draw of one texture needs
        struct ReadyRecorder {
            ReadyRecorder() {
                recorder.OpenPass({.width = kSide, .height = kSide});
                EXPECT_TRUE(recorder.BindPipeline(pipeline, 1));
                recorder.BindFrameGeometry(kIndexCount);
                recorder.SetConstantsBound(ConstantsSlot::Frame, true);
                recorder.BindTexture(0);
                block = recorder.AddInstanceBlock(2, kInstanceStride);
                EXPECT_TRUE(recorder.BindFrameInstances(block, 0));
            }

            GpuDrawAnswer Draw() {
                return recorder.CheckDraw(kIndexCount, 0, 1);
            }

            PipelineDesc pipeline = MakeInstancedPipeline();
            ListedFaults sink;
            GpuPassRecorder recorder{sink};
            GpuFrameInstances block;
        };

        void ExpectReason(const ListedFaults& sink, StringView part) {
            ASSERT_FALSE(sink.reasons.empty());
            EXPECT_NE(sink.reasons.back().find(part.data(), 0, part.size()), String::npos) << sink.reasons.back().c_str();
        }

    }  // namespace

    TEST(GpuPassRecorderTest, ADrawIsDroppedForTheFirstThingItLacks) {
        const PipelineDesc pipeline = MakeInstancedPipeline();
        ListedFaults sink;
        GpuPassRecorder recorder{sink};
        const auto dropped = [&](StringView reason) {
            EXPECT_EQ(recorder.CheckDraw(kIndexCount, 0, 3), GpuDrawAnswer::Dropped);
            ExpectReason(sink, reason);
        };

        dropped("outside a pass");
        recorder.OpenPass({.width = kSide, .height = kSide});
        dropped("without a pipeline");
        ASSERT_TRUE(recorder.BindPipeline(pipeline, 1));
        dropped("without a vertex buffer and an index buffer");
        recorder.BindFrameGeometry(kIndexCount - 1);
        dropped("before the constants");
        recorder.SetConstantsBound(ConstantsSlot::Frame, true);
        dropped("without a texture in slot 0");
        recorder.BindTexture(0);
        dropped("index");
        recorder.BindFrameGeometry(kIndexCount);
        dropped("instance");
        const GpuFrameInstances block = recorder.AddInstanceBlock(3, kInstanceStride);
        ASSERT_TRUE(recorder.BindFrameInstances(block, 0));

        EXPECT_EQ(recorder.CheckDraw(kIndexCount, 0, 3), GpuDrawAnswer::Draw);
    }

    TEST(GpuPassRecorderTest, ADrawThatShowsNothingIsNotRecordedAndIsNoFault) {
        ReadyRecorder ready;

        EXPECT_EQ(ready.recorder.CheckDraw(0, 0, 1), GpuDrawAnswer::Nothing);
        EXPECT_EQ(ready.recorder.CheckDraw(kIndexCount, 0, 0), GpuDrawAnswer::Nothing);
        EXPECT_FALSE(ready.recorder.SetViewport(kNoPixel));
        EXPECT_EQ(ready.Draw(), GpuDrawAnswer::Nothing);
        EXPECT_TRUE(ready.recorder.SetViewport(kWhole));
        EXPECT_FALSE(ready.recorder.SetScissor(kNoPixel));
        EXPECT_EQ(ready.Draw(), GpuDrawAnswer::Nothing);
        EXPECT_TRUE(ready.recorder.SetScissor(kWhole));
        EXPECT_EQ(ready.Draw(), GpuDrawAnswer::Draw);
        EXPECT_TRUE(ready.sink.faults.empty());
    }

    TEST(GpuPassRecorderTest, ABindTheDeviceHadNoMemoryForGivesUpWhatWasBound) {
        ReadyRecorder constants;
        constants.recorder.SetConstantsBound(ConstantsSlot::Frame, false);
        EXPECT_EQ(constants.Draw(), GpuDrawAnswer::Dropped);
        ExpectReason(constants.sink, "before the constants");

        ReadyRecorder geometry;
        geometry.recorder.GiveUpFrameGeometry();
        EXPECT_EQ(geometry.Draw(), GpuDrawAnswer::Dropped);
        ExpectReason(geometry.sink, "without a vertex buffer");
    }

    TEST(GpuPassRecorderTest, TheCallsOfASkippedPassAndOfAStoppedRecorderAreDroppedWithoutAWord) {
        ListedFaults sink;
        GpuPassRecorder recorder{sink};

        ASSERT_TRUE(recorder.MayBeginPass());
        recorder.SkipPass();
        EXPECT_FALSE(recorder.RequirePass("SetPipeline"));
        EXPECT_EQ(recorder.CheckDraw(kIndexCount, 0, 1), GpuDrawAnswer::Dropped);
        EXPECT_FALSE(recorder.EndPass());
        EXPECT_TRUE(sink.faults.empty());
        EXPECT_FALSE(recorder.EndPass());
        EXPECT_EQ(sink.faults, Vector<GpuFault>{GpuFault::PassOrder});

        recorder.Stop();
        EXPECT_FALSE(recorder.MayBeginPass());
        EXPECT_FALSE(recorder.RequirePass("SetPipeline"));
        EXPECT_EQ(sink.faults.size(), 1u);
    }

    TEST(GpuPassRecorderTest, TheRecordingDeviceRecordsNoDrawUnderAScissorOutsideItsTarget) {
        RecordingGpuDevice device;
        PipelineDesc desc;
        desc.shader = ShaderIds::lit3DInstanced;
        desc.vertexLayout.stride = kInstanceStride;
        desc.vertexLayout.AddAttribute(0, VertexFormat::Float4, 0);
        desc.depthTest = false;
        desc.depthWrite = false;
        desc.depthFormat = DepthFormat::None;
        const IntrusivePtr<IGpuPipeline> pipeline = Require(device.CreatePipeline(desc));
        const IntrusivePtr<RecordedRenderTarget> target = New<RecordedRenderTarget>(kSide, kSide, ColorFormat::Output);
        const Vector<std::byte> vertices(size_t{kIndexCount} * kInstanceStride);
        const Vector<uint32_t> indices{0, 1, 2};

        device.BeginPass({.target = target.Get()});
        device.SetPipeline(*pipeline);
        device.SetFrameGeometry(vertices, indices);
        device.SetScissor(Rect{kSide, 0.0f, 8.0f, 8.0f});
        device.DrawIndexed(kIndexCount, 0, 0);
        EXPECT_TRUE(device.draws.empty());
        device.SetScissor(kWhole);
        device.DrawIndexed(kIndexCount, 0, 0);

        EXPECT_EQ(device.draws.size(), 1u);
        EXPECT_TRUE(device.errors.empty()) << device.errors.front().c_str();
    }

    TEST(GpuPassRecorderTest, TheLogSaysAKindOfFaultOnce) {
        LogRecorder log;
        GpuFaultLog faults("TestGpuDevice");
        GpuPassRecorder recorder{faults};

        EXPECT_FALSE(recorder.RequirePass("SetPipeline"));
        EXPECT_FALSE(recorder.RequirePass("SetViewport"));
        EXPECT_FALSE(recorder.AcceptsSlot(kMaxTextureSlots));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"TestGpuDevice: ", "the call is dropped"}), 2u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"SetViewport"}), 0u);
    }

}  // namespace BECore::Tests
