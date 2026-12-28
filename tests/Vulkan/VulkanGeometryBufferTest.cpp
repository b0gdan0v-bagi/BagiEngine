#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanGeometryBuffer.h>
#include <CoreVulkan/VulkanGeometryPolicy.h>
#include <Vulkan/VulkanTestSupport.h>
#include <initializer_list>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSlots = 2;
        constexpr VkDeviceSize kMegabyte = 1024 * 1024;

        /// @p body gets a geometry buffer of every adapter. It records no command buffer, so no frame has a fence to wait for
        void ForEachGeometryBuffer(FunctionRef<void(VulkanGeometryBuffer& buffer)> body) {
            ForEachAdapter([&body](uint32_t adapterIndex) {
                VulkanDevice device;
                ASSERT_TRUE(device.InitializeHeadlessInstance().has_value());
                const std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> adapters = device.ListGraphicsDevices();
                ASSERT_TRUE(adapters.has_value());
                ASSERT_LT(adapterIndex, adapters->size());
                ASSERT_TRUE(device.InitializeHeadlessDevice((*adapters)[adapterIndex]).has_value());

                VulkanGeometryBuffer buffer;
                ASSERT_TRUE(buffer.Initialize(device, kSlots));
                body(buffer);
                buffer.Destroy(device.GetDevice());
                device.Destroy();
            });
        }

        void Frame(VulkanGeometryBuffer& buffer, uint32_t frame, std::initializer_list<VkDeviceSize> pieces) {
            buffer.BeginFrame(frame % kSlots);
            for (const VkDeviceSize piece : pieces) {
                VulkanGeometryBuffer::Allocation allocation;
                EXPECT_TRUE(buffer.Allocate(frame % kSlots, piece, 0, allocation));
            }
        }

    }  // namespace

    TEST(VulkanGeometryBufferTest, AGrowingPieceKeepsOnlyTheLargestChunkOfASlot) {
        ForEachGeometryBuffer([](VulkanGeometryBuffer& buffer) {
            constexpr uint32_t kFrames = 60;
            VkDeviceSize piece = 0;
            uint32_t framesThatMadeMemory = 0;
            for (uint32_t frame = 0; frame < kFrames; ++frame) {
                piece = kMegabyte + kMegabyte / 2 + frame * (kMegabyte / 10);
                buffer.BeginFrame(frame % kSlots);
                const VkDeviceSize before = buffer.GetCapacity();
                VulkanGeometryBuffer::Allocation allocation;
                ASSERT_TRUE(buffer.Allocate(frame % kSlots, piece, 0, allocation));
                if (buffer.GetCapacity() > before) {
                    ++framesThatMadeMemory;
                }
            }
            for (uint32_t slot = 0; slot < kSlots; ++slot) {
                buffer.BeginFrame(slot);
            }
            // 2, 4 and 8 MiB in each slot
            EXPECT_LE(framesThatMadeMemory, 3 * kSlots);
            EXPECT_LE(buffer.GetCapacity(), kSlots * VulkanGeometryPolicy::ChunkCapacity(piece));
        });
    }

    TEST(VulkanGeometryBufferTest, ASteadyOrShrinkingFrameMakesAndFreesNothing) {
        ForEachGeometryBuffer([](VulkanGeometryBuffer& buffer) {
            constexpr VkDeviceSize kSmall = 1000;
            constexpr VkDeviceSize kBig = 3 * kMegabyte;
            for (uint32_t frame = 0; frame < kSlots; ++frame) {
                Frame(buffer, frame, {kSmall, kBig, kSmall});
            }
            const VkDeviceSize warmedUp = buffer.GetCapacity();
            for (uint32_t frame = 0; frame < kSlots * 3; ++frame) {
                Frame(buffer, frame, {kSmall, kBig, kSmall});
                EXPECT_EQ(buffer.GetCapacity(), warmedUp) << "steady, frame " << frame;
            }
            for (uint32_t frame = 0; frame < kSlots * 3; ++frame) {
                Frame(buffer, frame, {kSmall});
                EXPECT_EQ(buffer.GetCapacity(), warmedUp) << "shrunk, frame " << frame;
            }
        });
    }

}  // namespace BECore::Tests
