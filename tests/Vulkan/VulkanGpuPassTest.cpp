#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanRenderTarget.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWidth = 64;
        constexpr uint32_t kHeight = 48;
        constexpr uint32_t kTargetWidth = 48;
        constexpr uint32_t kTargetHeight = 32;
        constexpr uint32_t kQuadIndexCount = 6;
        constexpr int kFrames = VulkanRendererBackend::kMaxFramesInFlight + 1;

        const Color kBackground{40, 90, 200, 255};
        const Color kOrange{220, 120, 30, 255};
        const Color kGreen{20, 200, 60, 255};
        const Color kPurple{150, 40, 180, 255};
        const Color kYellow{240, 220, 20, 255};
        const Color kGrey{90, 90, 90, 255};

        /// An axis-aligned quad in clip space (Y up), at the depth @p depth
        MeshData QuadData(float left, float bottom, float right, float top, float depth) {
            MeshData data;
            const Vec3 normal{0.0f, 0.0f, 1.0f};
            data.vertices = {Vertex3D{{left, bottom, depth}, normal, {0.0f, 1.0f}}, Vertex3D{{right, bottom, depth}, normal, {1.0f, 1.0f}}, Vertex3D{{right, top, depth}, normal, {1.0f, 0.0f}},
                             Vertex3D{{left, top, depth}, normal, {0.0f, 0.0f}}};
            data.indices = {0, 1, 2, 0, 2, 3};
            return data;
        }

        template <typename T>
        Span<const std::byte> BytesOf(const T& value) {
            return {reinterpret_cast<const std::byte*>(&value), sizeof(T)};
        }

        /// Draws flat colours through the device: no camera (positions are clip space) and a white ambient light only, so a pixel shows the tint
        struct Painter {
            explicit Painter(VulkanRendererBackend& backend, bool withDepth = true, BlendMode blend = BlendMode::Alpha) : device(backend.GetGpuDevice()) {
                if (!device) {
                    ADD_FAILURE() << "the backend has no GPU device";
                    return;
                }
                PipelineDesc desc = Renderer3D::MakeLitPipelineDesc();
                desc.blend = blend;
                if (!withDepth) {
                    desc.depthTest = false;
                    desc.depthWrite = false;
                    desc.depthFormat = DepthFormat::None;
                }
                std::expected<IntrusivePtr<IGpuPipeline>, String> made = device->CreatePipeline(desc);
                EXPECT_TRUE(made.has_value()) << made.error().c_str();
                if (made) {
                    pipeline = std::move(*made);
                }
                const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
                white = backend.CreateTexture(pixel.data(), 1, 1);

                frame.viewProjection = Mat4::Identity();
                frame.lightDirection = Vec4(0.0f, 0.0f, 1.0f, 0.0f);
                frame.lightColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
                frame.ambientColor = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
            }

            IntrusivePtr<Mesh> Quad(float left, float bottom, float right, float top, float depth = 0.5f) const {
                return Mesh::Create(*device, QuadData(left, bottom, right, top, depth));
            }

            /// Everything a draw needs but its buffers, inside a pass
            void Bind(const Color& color) const {
                device->SetPipeline(*pipeline);
                device->SetTexture(0, *white);
                const DrawConstants draw{Mat4::Identity(), ColorToLinear(color)};
                device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
                device->SetConstants(ConstantsSlot::Draw, BytesOf(draw));
            }

            void Draw(const Mesh& mesh, const Color& color) const {
                Bind(color);
                device->SetVertexBuffer(mesh.GetVertexBuffer());
                device->SetIndexBuffer(mesh.GetIndexBuffer(), Mesh::GetIndexType());
                device->DrawIndexed(mesh.IndexCount(), 0, 0);
            }

            /// A pass of one quad
            void Paint(const PassDesc& pass, const Mesh& mesh, const Color& color) const {
                device->BeginPass(pass);
                Draw(mesh, color);
                device->EndPass();
            }

            IGpuDevice* device = nullptr;
            IntrusivePtr<IGpuPipeline> pipeline;
            IntrusivePtr<ITexture> white;
            FrameConstants frame;
        };

        /// Writes quads into a depth texture in depth-only passes, with the clip space of the Painter
        struct DepthPainter {
            explicit DepthPainter(IGpuDevice& gpu) : device(gpu) {
                std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(Renderer3D::MakeShadowDepthPipelineDesc());
                EXPECT_TRUE(made.has_value()) << made.error().c_str();
                if (made) {
                    pipeline = std::move(*made);
                }
            }

            /// A pass of one quad
            void Paint(IGpuDepthTexture& depth, const Mesh& mesh, PassLoadOp loadOp = PassLoadOp::Clear) const {
                PassDesc pass;
                pass.colorAttachment = false;
                pass.depth = PassDepth{&depth, loadOp, 1.0f};
                device.BeginPass(pass);
                device.SetPipeline(*pipeline);
                const ShadowPassConstants frame{Mat4::Identity()};
                const DrawConstants draw{Mat4::Identity(), Vec4{}};
                device.SetConstants(ConstantsSlot::Frame, BytesOf(frame));
                device.SetConstants(ConstantsSlot::Draw, BytesOf(draw));
                device.SetVertexBuffer(mesh.GetVertexBuffer());
                device.SetIndexBuffer(mesh.GetIndexBuffer(), Mesh::GetIndexType());
                device.DrawIndexed(mesh.IndexCount(), 0, 0);
                device.EndPass();
            }

            IGpuDevice& device;
            IntrusivePtr<IGpuPipeline> pipeline;
        };

        /// A pass that keeps the colour, with the depth attachment @p depth loaded as @p depthLoadOp says
        PassDesc LoadingPass(IGpuDepthTexture* depth, PassLoadOp depthLoadOp = PassLoadOp::Clear) {
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            if (depth != nullptr) {
                pass.depth = PassDepth{depth, depthLoadOp, 1.0f};
            }
            return pass;
        }

        /// The pixels of a render target a submitted frame has drawn
        PixelBuffer ReadTarget(VulkanRendererBackend& backend, IRenderTarget& target) {
            const auto& vkTarget = static_cast<const VulkanRenderTarget&>(target);
            const VulkanDevice& device = backend.GetVulkanDevice();
            PixelBuffer image;
            image.width = target.GetWidth();
            image.height = target.GetHeight();
            image.rgba.resize(static_cast<size_t>(image.width) * image.height * kPixelChannels);

            const VulkanBufferMemory readback =
                CreateBufferWithMemory(device, image.rgba.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            const VkCommandBuffer cmd = readback.buffer != VK_NULL_HANDLE ? device.BeginSingleTimeCommands(backend.GetCommandPool()) : VkCommandBuffer{VK_NULL_HANDLE};
            if (cmd == VK_NULL_HANDLE) {
                ADD_FAILURE() << "the target cannot be read back";
                return {};
            }

            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = vkTarget.GetImage();
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            // The layout a target is left in between passes: another one is a validation error here
            barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {image.width, image.height, 1};
            vkCmdCopyImageToBuffer(cmd, vkTarget.GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);

            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcAccessMask = 0;
            barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            VkMemoryBarrier toHost{};
            toHost.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
            EXPECT_TRUE(device.EndSingleTimeCommands(backend.GetCommandPool(), cmd));

            void* mapped = nullptr;
            if (vkMapMemory(device.GetDevice(), readback.memory, 0, image.rgba.size(), 0, &mapped) == VK_SUCCESS) {
                // Blue first in the image, red first in a PixelBuffer
                const auto* bgra = static_cast<const uint8_t*>(mapped);
                for (size_t i = 0; i < image.rgba.size(); i += kPixelChannels) {
                    image.rgba[i] = bgra[i + 2];
                    image.rgba[i + 1] = bgra[i + 1];
                    image.rgba[i + 2] = bgra[i];
                    image.rgba[i + 3] = bgra[i + 3];
                }
            } else {
                ADD_FAILURE() << "the readback memory cannot be mapped";
            }
            vkDestroyBuffer(device.GetDevice(), readback.buffer, nullptr);
            vkFreeMemory(device.GetDevice(), readback.memory, nullptr);
            return image;
        }

        /// A cube in front of the default camera that shows its tint, wide enough to hold the middle of the output and no more
        struct TintedCube {
            TintedCube(IGpuDevice& device, const Color& tint) : mesh(Mesh::Create(device, MakeUnitCube())) {
                scene.light.intensity = 0.0f;
                scene.ambient.intensity = 1.0f;
                scene.instances.push_back(MeshInstance{mesh.Get(), Material{{}, tint}, Mat4::Scale(Vec3{2.0f, 2.0f, 2.0f})});
            }

            void Render(VulkanRendererBackend& backend, Renderer3D& renderer3D) const {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            }

            IntrusivePtr<Mesh> mesh;
            Scene3D scene;
        };

        size_t FramebufferCount(VulkanRendererBackend& backend) {
            return static_cast<VulkanGpuDevice&>(*backend.GetGpuDevice()).GetResources().GetFramebuffers().GetCount();
        }

        /// A colour added to or multiplied with another in linear light, as an sRGB value again
        uint8_t Encode(float linear) {
            const float clamped = std::clamp(linear, 0.0f, 1.0f);
            const float srgb = clamped <= 0.0031308f ? clamped * 12.92f : 1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f;
            return static_cast<uint8_t>(std::lround(srgb * 255.0f));
        }

    }  // namespace

    TEST(VulkanGpuPassTest, APassIntoTheBoundTargetKeepsItsClearColourAndThe2DDrawsAroundIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            ASSERT_TRUE(target && backend.GetGpuDevice());
            const TintedCube cube(*backend.GetGpuDevice(), kPurple);
            Renderer3D renderer3D;
            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                    backend.Clear(kGreen);
                    backend.SetRenderTarget(target.Get());
                    backend.DrawFilledRect(0.0f, 0.0f, 8.0f, kTargetHeight, kOrange);
                    cube.Render(backend, renderer3D);
                    // The target is the output still
                    EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kTargetWidth));
                    backend.DrawFilledRect(kTargetWidth - 8.0f, 0.0f, 8.0f, kTargetHeight, kYellow);
                    backend.DrawFilledRect(23.0f, 15.0f, 3.0f, 3.0f, kGrey);
                    backend.UnsetRenderTarget();
                    EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
                });
                ExpectPixel(back, 4, 4, kBackground);
                ExpectPixel(back, 24, 16, kBackground);

                const PixelBuffer drawn = ReadTarget(backend, *target);
                ExpectPixel(drawn, 3, 16, kOrange);
                ExpectPixel(drawn, kTargetWidth - 4, 16, kYellow);
                ExpectPixel(drawn, 20, 16, kPurple);
                ExpectPixel(drawn, 24, 16, kGrey);
                ExpectPixel(drawn, 24, 2, kGreen);
                ExpectPixel(drawn, 12, 16, kGreen);
            }
        });
    }

    TEST(VulkanGpuPassTest, AnExplicitTargetIsDrawnWithoutBeingBoundAndKeepsItsContent) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            const IntrusivePtr<IRenderTarget> bound = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            const Painter painter(backend);
            ASSERT_TRUE(target && bound && painter.device);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kTargetWidth, kTargetHeight);
            const IntrusivePtr<Mesh> leftHalf = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
            const IntrusivePtr<Mesh> bottomRight = painter.Quad(0.0f, -1.0f, 1.0f, 0.0f);
            const IntrusivePtr<Mesh> topRight = painter.Quad(0.5f, 0.5f, 1.0f, 1.0f);
            PassDesc pass = LoadingPass(depth.Get());
            pass.target = target.Get();
            // Nothing has been drawn into the target, so the first load clears it to this
            pass.clearColor = kPurple;

            const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                painter.Paint(pass, *leftHalf, kGreen);
                EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
                backend.DrawFilledRect(16.0f, 0.0f, 8.0f, 8.0f, kYellow);
            });
            ExpectPixel(back, 4, 4, kOrange);
            ExpectPixel(back, 20, 4, kYellow);
            ExpectPixel(back, 12, 30, kBackground);
            PixelBuffer drawn = ReadTarget(backend, *target);
            ExpectPixel(drawn, 8, 16, kGreen);
            ExpectPixel(drawn, 40, 16, kPurple);

            pass.clearColor = kGrey;
            CaptureFrame(backend, kBackground, [&] { painter.Paint(pass, *bottomRight, kOrange); });
            drawn = ReadTarget(backend, *target);
            ExpectPixel(drawn, 8, 16, kGreen);
            ExpectPixel(drawn, 40, 8, kPurple);
            ExpectPixel(drawn, 40, 24, kOrange);

            // While another target is bound: the pass goes where it says, and the 2D draws stay with the bound one
            CaptureFrame(backend, kBackground, [&] {
                backend.Clear(kGrey);
                backend.SetRenderTarget(bound.Get());
                backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                painter.Paint(pass, *topRight, kYellow);
                backend.DrawFilledRect(16.0f, 0.0f, 8.0f, 8.0f, kGreen);
                backend.UnsetRenderTarget();
            });
            drawn = ReadTarget(backend, *target);
            ExpectPixel(drawn, 44, 3, kYellow);
            ExpectPixel(drawn, 8, 16, kGreen);
            const PixelBuffer other = ReadTarget(backend, *bound);
            ExpectPixel(other, 4, 4, kOrange);
            ExpectPixel(other, 20, 4, kGreen);
            ExpectPixel(other, 44, 3, kGrey);
        });
    }

    TEST(VulkanGpuPassTest, A3DPassThatLoadsKeepsThe2DDrawsBeforeItAndTakesTheOnesAfter) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend);
            ASSERT_TRUE(painter.device);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);
            const IntrusivePtr<Mesh> middle = painter.Quad(-0.25f, -0.5f, 0.25f, 0.5f);
            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kOrange);
                    painter.Paint(LoadingPass(depth.Get()), *middle, kGreen);
                    backend.DrawFilledRect(48.0f, 4.0f, 8.0f, 8.0f, kYellow);
                    painter.Paint(LoadingPass(depth.Get()), *middle, kPurple);
                    backend.DrawFilledRect(30.0f, 22.0f, 4.0f, 4.0f, kGrey);
                });
                ExpectPixel(image, 8, 8, kOrange);
                ExpectPixel(image, 52, 8, kYellow);
                ExpectPixel(image, 26, 24, kPurple);
                ExpectPixel(image, 32, 24, kGrey);
                ExpectPixel(image, 8, 40, kBackground);
            }
        });
    }

    TEST(VulkanGpuPassTest, PassesThatShareADepthTextureAndLoadItHideWhatIsBehind) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend);
            ASSERT_TRUE(painter.device);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);
            const IntrusivePtr<Mesh> nearLeft = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f, 0.3f);
            const IntrusivePtr<Mesh> farWhole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f, 0.7f);
            const IntrusivePtr<Mesh> fartherMiddle = painter.Quad(-0.25f, -0.25f, 0.25f, 0.25f, 0.9f);
            const IntrusivePtr<Mesh> farthestWhole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f, 0.95f);

            const PixelBuffer first = CaptureFrame(backend, kBackground, [&] {
                // Nothing has written the depth texture, so this load clears it
                painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *nearLeft, kGreen);
                backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kYellow);
                painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *farWhole, kOrange);
                // A cleared depth forgets what is in front
                painter.Paint(LoadingPass(depth.Get()), *fartherMiddle, kPurple);
            });
            ExpectPixel(first, 16, 40, kGreen);
            ExpectPixel(first, 8, 8, kYellow);
            ExpectPixel(first, 56, 40, kOrange);
            ExpectPixel(first, 32, 24, kPurple);

            // The next frame loads what the last pass left: the middle holds a nearer depth than the quad drawn now
            const PixelBuffer second = CaptureFrame(backend, kBackground, [&] { painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *farthestWhole, kGrey); });
            ExpectPixel(second, 32, 24, kBackground);
            ExpectPixel(second, 56, 40, kGrey);
        });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassWritesTheDepthThatAColorPassLoads) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend);
            ASSERT_TRUE(painter.device);
            const DepthPainter depthPainter(*painter.device);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);
            // Off centre both ways, so a flipped axis shows
            const IntrusivePtr<Mesh> topLeft = painter.Quad(-1.0f, 0.0f, 0.0f, 1.0f, 0.3f);
            const IntrusivePtr<Mesh> bottomRight = painter.Quad(0.0f, -1.0f, 1.0f, 0.0f, 0.3f);
            const IntrusivePtr<Mesh> behind = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f, 0.7f);

            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    // The first thing of the frame: the back buffer is still unwritten, so the load below clears it to the colour of the frame
                    depthPainter.Paint(*depth, *topLeft);
                    depthPainter.Paint(*depth, *bottomRight, PassLoadOp::Load);
                    painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *behind, kOrange);
                });
                ExpectPixel(image, 16, 12, kBackground);
                ExpectPixel(image, 48, 36, kBackground);
                ExpectPixel(image, 48, 12, kOrange);
                ExpectPixel(image, 16, 36, kOrange);
            }
        });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassKeepsThe2DDrawsAroundItOnTheBackBuffer) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend);
            ASSERT_TRUE(painter.device);
            const DepthPainter depthPainter(*painter.device);
            // Of a size of its own: the pass takes it from the texture, not from the output
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth * 2, kHeight / 2);
            const IntrusivePtr<Mesh> whole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f);

            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kOrange);
                    depthPainter.Paint(*depth, *whole);
                    EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
                    backend.DrawFilledRect(48.0f, 4.0f, 8.0f, 8.0f, kYellow);
                    // And the last thing of the frame
                    depthPainter.Paint(*depth, *whole);
                });
                ExpectPixel(image, 8, 8, kOrange);
                ExpectPixel(image, 52, 8, kYellow);
                ExpectPixel(image, 32, 24, kBackground);
                ExpectPixel(image, 56, 40, kBackground);
            }
        });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassKeepsTheBoundTargetAndTheColorPassThatLoadsAfterIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            const Painter painter(backend);
            ASSERT_TRUE(target && painter.device);
            const DepthPainter depthPainter(*painter.device);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kTargetWidth, kTargetHeight);
            const IntrusivePtr<IGpuDepthTexture> other = painter.device->CreateDepthTexture(kWidth, kHeight);
            const IntrusivePtr<Mesh> leftHalf = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f, 0.3f);
            const IntrusivePtr<Mesh> middle = painter.Quad(-0.5f, -0.5f, 0.5f, 0.5f, 0.7f);

            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                    backend.Clear(kGreen);
                    backend.SetRenderTarget(target.Get());
                    backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                    depthPainter.Paint(*other, *middle);
                    backend.DrawFilledRect(40.0f, 0.0f, 8.0f, 8.0f, kYellow);
                    depthPainter.Paint(*depth, *leftHalf);
                    // The left half of the quad lies behind what the depth-only pass wrote
                    painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *middle, kPurple);
                    depthPainter.Paint(*other, *middle);
                    backend.DrawFilledRect(40.0f, 24.0f, 8.0f, 8.0f, kGrey);
                    EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kTargetWidth));
                    backend.UnsetRenderTarget();
                });
                ExpectPixel(back, 32, 24, kBackground);

                const PixelBuffer drawn = ReadTarget(backend, *target);
                ExpectPixel(drawn, 4, 4, kOrange);
                ExpectPixel(drawn, 44, 4, kYellow);
                ExpectPixel(drawn, 44, 28, kGrey);
                ExpectPixel(drawn, 18, 16, kGreen);
                ExpectPixel(drawn, 30, 16, kPurple);
                ExpectPixel(drawn, 4, 28, kGreen);
            }
        });
    }

    TEST(VulkanGpuPassTest, ANewSizeBetweenFramesGetsANewDepthTextureWhileFramesAreInFlight) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            IntrusivePtr<IRenderTarget> small = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            IntrusivePtr<IRenderTarget> large = backend.CreateRenderTarget(kTargetWidth * 2, kTargetHeight * 2);
            ASSERT_TRUE(small && large && backend.GetGpuDevice());
            const TintedCube cube(*backend.GetGpuDevice(), kPurple);
            Renderer3D renderer3D;
            const auto drawInto = [&](IRenderTarget& target) {
                backend.Clear(kGreen);
                backend.SetRenderTarget(&target);
                cube.Render(backend, renderer3D);
                backend.UnsetRenderTarget();
            };
            // Nothing waits between these: the depth texture of a frame goes while the frame may be in flight
            for (int frame = 0; frame < kFrames * 2; ++frame) {
                backend.BeginFrame(kBackground);
                drawInto(frame % 2 == 0 ? *small : *large);
                backend.Present();
            }
            // The framebuffers of the replaced depth textures went with them
            EXPECT_EQ(FramebufferCount(backend), 1u);
            CaptureFrame(backend, kBackground, [&] {
                drawInto(*small);
                drawInto(*large);
                cube.Render(backend, renderer3D);
            });
            const PixelBuffer smallImage = ReadTarget(backend, *small);
            ExpectPixel(smallImage, kTargetWidth / 2, kTargetHeight / 2, kPurple);
            ExpectPixel(smallImage, 2, 2, kGreen);
            const PixelBuffer largeImage = ReadTarget(backend, *large);
            ExpectPixel(largeImage, kTargetWidth, kTargetHeight, kPurple);
            ExpectPixel(largeImage, 2, 2, kGreen);

            // And those of a target go with the target
            backend.BeginFrame(kBackground);
            drawInto(*small);
            backend.Present();
            const size_t before = FramebufferCount(backend);
            small = {};
            EXPECT_EQ(FramebufferCount(backend), before - 1);
            large = {};
            CaptureFrame(backend, kBackground, [&] { cube.Render(backend, renderer3D); });
        });
    }

    TEST(VulkanGpuPassTest, ShortIndicesReadFromTheFirstIndexWithTheVertexOffsetAdded) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend);
            ASSERT_TRUE(painter.device);
            const MeshData left = QuadData(-1.0f, -1.0f, 0.0f, 1.0f, 0.5f);
            const MeshData right = QuadData(0.0f, -1.0f, 1.0f, 1.0f, 0.5f);
            Vector<Vertex3D> vertices = left.vertices;
            vertices.insert(vertices.end(), right.vertices.begin(), right.vertices.end());
            const Array<uint16_t, kQuadIndexCount> indices{0, 1, 2, 0, 2, 3};
            const Span<const std::byte> vertexBytes{reinterpret_cast<const std::byte*>(vertices.data()), vertices.size() * sizeof(Vertex3D)};
            const IntrusivePtr<IGpuBuffer> vertexBuffer = painter.device->CreateBuffer({BufferUsage::Vertex, static_cast<uint32_t>(vertexBytes.size()), {}}, vertexBytes);
            const IntrusivePtr<IGpuBuffer> indexBuffer = painter.device->CreateBuffer({BufferUsage::Index, sizeof(indices), {}}, BytesOf(indices));
            ASSERT_TRUE(vertexBuffer && indexBuffer);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.device->BeginPass(LoadingPass(depth.Get()));
                painter.Bind(kOrange);
                painter.device->SetVertexBuffer(*vertexBuffer);
                painter.device->SetIndexBuffer(*indexBuffer, IndexType::Uint16);
                // The four vertices of the right quad
                painter.device->DrawIndexed(kQuadIndexCount, 0, 4);
                // The second triangle alone, the upper left half of the left quad; the bound pipeline keeps the Frame block
                const DrawConstants green{Mat4::Identity(), ColorToLinear(kGreen)};
                painter.device->SetConstants(ConstantsSlot::Draw, BytesOf(green));
                painter.device->DrawIndexed(3, 3, 0);
                painter.device->EndPass();
            });
            ExpectPixel(image, 48, 12, kOrange);
            ExpectPixel(image, 48, 36, kOrange);
            ExpectPixel(image, 6, 8, kGreen);
            ExpectPixel(image, 26, 40, kBackground);
        });
    }

    TEST(VulkanGpuPassTest, AnAddAndAMultiplyPipelineCombineWithWhatIsThereInLinearLight) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter add(backend, false, BlendMode::Add);
            const Painter multiply(backend, false, BlendMode::Multiply);
            ASSERT_TRUE(add.device);
            const IntrusivePtr<Mesh> left = add.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
            const IntrusivePtr<Mesh> right = add.Quad(0.0f, -1.0f, 1.0f, 1.0f);
            const Color added{150, 60, 0, 255};
            const Color factor{255, 128, 0, 255};

            const PixelBuffer image = CaptureFrame(backend, kGrey, [&] {
                add.Paint(LoadingPass(nullptr), *left, added);
                multiply.Paint(LoadingPass(nullptr), *right, factor);
            });
            const float grey = SrgbToLinear(kGrey.r);
            ExpectPixel(image, 16, 24, Color{Encode(grey + SrgbToLinear(added.r)), Encode(grey + SrgbToLinear(added.g)), kGrey.b, 255});
            ExpectPixel(image, 48, 24, Color{kGrey.r, Encode(grey * SrgbToLinear(factor.g)), 0, 255});
        });
    }

    TEST(VulkanGpuPassTest, ViewportAndScissorAreInTargetPixelsFromTheTopAndCutToTheTarget) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend, false);
            ASSERT_TRUE(painter.device);
            const IntrusivePtr<Mesh> whole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f);
            const IntrusivePtr<Mesh> upperHalf = painter.Quad(-1.0f, 0.0f, 1.0f, 1.0f);
            const Rect target{0.0f, 0.0f, kWidth, kHeight};

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.device->BeginPass(LoadingPass(nullptr));
                painter.device->SetScissor(Rect{8.0f, 4.0f, 16.0f, 12.0f});
                painter.Draw(*whole, kOrange);
                painter.device->SetScissor(Rect{200.0f, 200.0f, 8.0f, 8.0f});
                painter.Draw(*whole, kGrey);
                painter.device->SetScissor(target);
                painter.device->SetViewport(Rect{40.0f, 28.0f, 16.0f, 12.0f});
                painter.Draw(*whole, kGreen);
                painter.device->SetViewport(Rect{-10.0f, 38.0f, 20.0f, 100.0f});
                painter.Draw(*whole, kPurple);
                painter.device->SetViewport(Rect{100.0f, 0.0f, 8.0f, 8.0f});
                painter.Draw(*whole, kGrey);
                painter.device->EndPass();
                // A new pass starts with the whole target again; Y of the clip space points up
                painter.device->BeginPass(LoadingPass(nullptr));
                painter.device->SetScissor(Rect{32.0f, 0.0f, 32.0f, 48.0f});
                painter.Draw(*upperHalf, kYellow);
                painter.device->EndPass();
            });
            ExpectPixel(image, 9, 5, kOrange);
            ExpectPixel(image, 22, 14, kOrange);
            ExpectPixel(image, 5, 5, kBackground);
            ExpectPixel(image, 26, 10, kBackground);
            ExpectPixel(image, 16, 18, kBackground);
            ExpectPixel(image, 41, 29, kGreen);
            ExpectPixel(image, 54, 38, kGreen);
            ExpectPixel(image, 36, 34, kBackground);
            ExpectPixel(image, 48, 43, kBackground);
            ExpectPixel(image, 2, 40, kPurple);
            ExpectPixel(image, 8, 46, kPurple);
            ExpectPixel(image, 13, 43, kBackground);
            ExpectPixel(image, 48, 2, kYellow);
            ExpectPixel(image, 48, 22, kYellow);
            ExpectPixel(image, 48, 26, kBackground);
            ExpectPixel(image, 28, 2, kBackground);
        });
    }

    TEST(VulkanGpuPassTest, ABrokenCallIsDroppedWithoutHarmToTheDrawsThatFollow) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend);
            const Painter flat(backend, false);
            ASSERT_TRUE(painter.device);
            IGpuDevice& device = *painter.device;
            const IntrusivePtr<IGpuDepthTexture> depth = device.CreateDepthTexture(kWidth, kHeight);
            const IntrusivePtr<IGpuDepthTexture> wrongSize = device.CreateDepthTexture(kWidth / 2, kHeight);
            const IntrusivePtr<Mesh> left = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
            const IntrusivePtr<Mesh> whole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f, 0.1f);
            const DrawConstants draw{Mat4::Identity(), ColorToLinear(kOrange)};
            const auto everyCallOfAPass = [&] {
                device.BeginPass(LoadingPass(depth.Get()));
                painter.Draw(*whole, kGrey);
                device.EndPass();
            };

            // Between frames nothing is recorded and nothing is wrong
            everyCallOfAPass();

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.Draw(*whole, kGrey);
                device.EndPass();
                device.BeginPass(LoadingPass(wrongSize.Get()));
                painter.Draw(*whole, kGrey);

                device.BeginPass(LoadingPass(depth.Get()));
                device.BeginPass(LoadingPass(depth.Get()));
                device.DrawIndexed(kQuadIndexCount, 0, 0);
                device.SetConstants(ConstantsSlot::Draw, BytesOf(draw));
                device.SetPipeline(*flat.pipeline);
                device.SetPipeline(*painter.pipeline);
                device.DrawIndexed(kQuadIndexCount, 0, 0);
                device.SetVertexBuffer(whole->GetIndexBuffer());
                device.SetIndexBuffer(whole->GetVertexBuffer(), IndexType::Uint32);
                device.SetVertexBuffer(whole->GetVertexBuffer());
                device.SetIndexBuffer(whole->GetIndexBuffer(), IndexType::Uint32);
                device.DrawIndexed(kQuadIndexCount, 0, 0);
                device.SetConstants(ConstantsSlot::Frame, BytesOf(draw));
                device.SetConstants(ConstantsSlot::Frame, BytesOf(painter.frame));
                device.SetConstants(ConstantsSlot::Draw, BytesOf(draw));
                device.DrawIndexed(kQuadIndexCount, 0, 0);
                device.SetTexture(kMaxTextureSlots, *painter.white);
                device.SetTexture(0, *painter.white);
                device.DrawIndexed(kQuadIndexCount, 1, 0);
                backend.DrawFilledRect(40.0f, 8.0f, 8.0f, 8.0f, kGrey);
                painter.Draw(*left, kGreen);
                // The pass is left open
            });
            ExpectPixel(image, 16, 24, kGreen);
            ExpectPixel(image, 44, 12, kBackground);
            ExpectPixel(image, 56, 40, kBackground);

            // The same on a bound target that is left bound
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kWidth, kHeight);
            ASSERT_TRUE(target);
            CaptureFrame(backend, kBackground, [&] {
                backend.Clear(kPurple);
                backend.SetRenderTarget(target.Get());
                device.BeginPass(LoadingPass(depth.Get()));
                painter.Draw(*left, kYellow);
            });
            const PixelBuffer drawn = ReadTarget(backend, *target);
            ExpectPixel(drawn, 16, 24, kYellow);
            ExpectPixel(drawn, 48, 24, kPurple);

            const PixelBuffer after = CaptureFrame(backend, kBackground, [&] {
                painter.Paint(LoadingPass(depth.Get()), *left, kOrange);
                backend.DrawFilledRect(40.0f, 8.0f, 8.0f, 8.0f, kYellow);
            });
            ExpectPixel(after, 16, 24, kOrange);
            ExpectPixel(after, 44, 12, kYellow);

            // A depth-only pass takes no colour pipeline, and a colour pass no depth-only one
            const DepthPainter depthPainter(device);
            const PixelBuffer mixed = CaptureFrame(backend, kBackground, [&] {
                PassDesc depthOnly;
                depthOnly.colorAttachment = false;
                depthOnly.depth = PassDepth{depth.Get(), PassLoadOp::Clear, 1.0f};
                device.BeginPass(depthOnly);
                painter.Draw(*whole, kGrey);
                device.EndPass();
                device.BeginPass(LoadingPass(depth.Get()));
                device.SetPipeline(*depthPainter.pipeline);
                device.DrawIndexed(kQuadIndexCount, 0, 0);
                painter.Draw(*left, kGreen);
                device.EndPass();
            });
            ExpectPixel(mixed, 16, 24, kGreen);
            ExpectPixel(mixed, 48, 24, kBackground);
        });
    }

    TEST(VulkanGpuPassTest, WhatOutlivesDestroyIsHarmlessAndTheBackendStartedAgainDraws3D) {
        ForEachAdapter([](uint32_t adapter) {
            const IntrusivePtr<VulkanRendererBackend> backend = New<VulkanRendererBackend>();
            EXPECT_EQ(backend->GetGpuDevice(), nullptr);
            ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight, adapter).has_value());
            const IntrusivePtr<IGpuDevice> old(backend->GetGpuDevice());
            ASSERT_TRUE(old);
            const TintedCube oldCube(*old, kPurple);
            const IntrusivePtr<IGpuDepthTexture> oldDepth = old->CreateDepthTexture(kWidth, kHeight);
            Renderer3D renderer3D;
            ExpectPixel(CaptureFrame(*backend, kBackground, [&] { oldCube.Render(*backend, renderer3D); }), kWidth / 2, kHeight / 2, kPurple);

            // A target is released before Destroy(), here while it is bound in a frame that is never presented
            {
                const IntrusivePtr<IRenderTarget> boundTarget = backend->CreateRenderTarget(kTargetWidth, kTargetHeight);
                backend->BeginFrame(kBackground);
                backend->SetRenderTarget(boundTarget.Get());
            }
            backend->Destroy();

            EXPECT_EQ(backend->GetGpuDevice(), nullptr);
            EXPECT_NE(backend->GetNoGpuDeviceReason().find("not started"), String::npos);
            EXPECT_FALSE(old->CreateBuffer({BufferUsage::Vertex, sizeof(Vertex3D), {}}, {}));
            EXPECT_FALSE(old->CreateDepthTexture(kWidth, kHeight));
            EXPECT_FALSE(old->CreatePipeline(Renderer3D::MakeLitPipelineDesc()).has_value());
            old->BeginPass(LoadingPass(oldDepth.Get()));
            old->SetVertexBuffer(oldCube.mesh->GetVertexBuffer());
            old->DrawIndexed(kQuadIndexCount, 0, 0);
            old->EndPass();

            ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight, adapter).has_value());
            ASSERT_NE(backend->GetGpuDevice(), nullptr);
            EXPECT_NE(backend->GetGpuDevice(), old.Get());
            {
                const TintedCube newCube(*backend->GetGpuDevice(), kOrange);
                // The mesh of the old device draws nothing on the new one
                const PixelBuffer stale = CaptureFrame(*backend, kBackground, [&] { oldCube.Render(*backend, renderer3D); });
                ExpectPixel(stale, kWidth / 2, kHeight / 2, kBackground);
                const PixelBuffer image = CaptureFrame(*backend, kBackground, [&] { newCube.Render(*backend, renderer3D); });
                ExpectPixel(image, kWidth / 2, kHeight / 2, kOrange);
                renderer3D.Reset();
            }
            backend->Destroy();
        });
    }

}  // namespace BECore::Tests
