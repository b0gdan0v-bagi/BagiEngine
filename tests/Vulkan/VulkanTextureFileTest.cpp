#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreVulkan/VulkanTextureLoader.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 32;
        constexpr uint32_t kTextureWidth = 8;
        constexpr uint32_t kTextureHeight = 4;
        constexpr uint32_t kLevels = 4;
        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};

        // The backend as the active renderer, which is what its loader asks for
        class ActiveRenderer {
        public:
            explicit ActiveRenderer(VulkanRendererBackend& backend) {
                CoreManager::GetRendererManager().SetRenderer(IntrusivePtr<IRenderer>(&backend));
            }
            ~ActiveRenderer() {
                CoreManager::GetRendererManager().SetRenderer({});
            }
            ActiveRenderer(const ActiveRenderer&) = delete;
            ActiveRenderer& operator=(const ActiveRenderer&) = delete;
        };

        String WritePng(const TestTempFolder& folder, const char* name) {
            PixelBuffer image;
            image.width = kTextureWidth;
            image.height = kTextureHeight;
            for (uint32_t pixel = 0; pixel < kTextureWidth * kTextureHeight; ++pixel) {
                image.rgba.insert(image.rgba.end(), {kRed.r, kRed.g, kRed.b, kRed.a});
            }
            const std::expected<PngImage, String> png = EncodePng(image, 0);
            if (!png) {
                ADD_FAILURE() << png.error().c_str();
                return {};
            }
            return folder.Write(name, String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        }

    }  // namespace

    TEST(VulkanTextureFileTest, ARequestedFileIsUploadedByUpdateWithItsMipsAndDrawn) {
        ForEachOffscreenBackend(kSide, kSide, [](VulkanRendererBackend& backend) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("vulkan_requested_texture");
            const String path = WritePng(folder, "requested.png");
            // A manager of its own: its textures go before the backend does
            ResourceManager resources;
            resources.RegisterLoader(New<VulkanTextureLoader>());

            const AsyncHandle<ITexture> handle = resources.Request<ITexture>(path.c_str());
            ASSERT_TRUE(WaitUntil([&resources] {
                resources.Update();
                return resources.GetPendingCount() == 0;
            }));

            ASSERT_TRUE(handle.IsReady());
            ITexture& texture = *handle.Get();
            EXPECT_EQ(texture.GetMipLevelCount(), kLevels);
            const PixelBuffer frame =
                CaptureFrame(backend, kBackground, [&backend, &texture] { backend.DrawTexture(texture, nullptr, 0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide)); });
            ExpectPixel(frame, kSide / 2, kSide / 2, kRed);
        });
    }

}  // namespace BECore::Tests
