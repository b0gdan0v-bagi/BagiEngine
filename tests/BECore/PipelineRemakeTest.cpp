#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <Common/RecordingGpuDevice.h>

namespace BECore::Tests {

    TEST(PipelineRemakeTest, APipelineIsMadeOnceAndARefusalIsAskedAgain) {
        RecordingGpuDevice device;
        PipelineDesc desc;
        desc.shader = "PipelineRemakeTest"_intern;
        IntrusivePtr<IGpuPipeline> pipeline;

        device.refusePipeline = [](const PipelineDesc&) { return true; };
        for (uint32_t attempt = 1; attempt <= 2; ++attempt) {
            const std::expected<void, String> refused = MakePipelineOnce(device, desc, pipeline, "SomePass");
            ASSERT_FALSE(refused);
            EXPECT_EQ(refused.error(), "SomePass: the pipeline PipelineRemakeTest was refused: refused by the test");
            EXPECT_FALSE(pipeline);
            EXPECT_EQ(device.pipelinesRefused, attempt);
        }

        device.refusePipeline = {};
        ASSERT_TRUE(MakePipelineOnce(device, desc, pipeline, "SomePass"));
        const IGpuPipeline* const made = pipeline.Get();
        ASSERT_NE(made, nullptr);
        ASSERT_TRUE(MakePipelineOnce(device, desc, pipeline, "SomePass"));
        EXPECT_EQ(pipeline.Get(), made);
        EXPECT_EQ(device.pipelinesCreated, 1u);
    }

}  // namespace BECore::Tests
