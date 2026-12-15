#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/GpuBlockCases.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreWebGl/WebGlTexture.h>
#include <Events/SDLEvents.h>
#include <SDL3/SDL_video.h>
#include <WebGl/WebGlTestSupport.h>
#include <emscripten/em_asm.h>

namespace BECore::Tests {

    namespace {

        // Where CMakeLists.txt preloads CookedSample/
        constexpr const char* kPicture = "/cooked_sample/picture.png";
        constexpr const char* kFlatPicture = "/cooked_sample/flat.png";
        const Color kBackground{10, 20, 30, 255};

        IntrusivePtr<ITexture> Upload(WebGlRendererBackend& backend, PoolString path, const TextureImage& image) {
            if (const BlockImage* blocks = std::get_if<BlockImage>(&image)) {
                return backend.CreateFileTexture(path, *blocks);
            }
            const RgbaLevels& rgba = std::get<RgbaLevels>(image);
            return backend.CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
        }

        PixelBuffer DrawCorner(WebGlRendererBackend& backend, ITexture& texture, float side) {
            return CaptureFrame(backend, kBackground, [&] { backend.DrawTexture(texture, nullptr, 0.0f, 0.0f, side, side); });
        }

        // The device reset counts on GL calls without a current context being ignored, as Android does; a page throws. While this lives the
        // context stays current, and the deletes reach the old objects: Emscripten gives no name twice
        class ContextKeptCurrent {
        public:
            ContextKeptCurrent() {
                EM_ASM({
                    GL.makeContextCurrentOfPage = GL.makeContextCurrent;
                    GL.makeContextCurrent = function(handle) {
                        return handle ? GL.makeContextCurrentOfPage(handle) : true;
                    };
                });
            }
            ~ContextKeptCurrent() {
                EM_ASM({ GL.makeContextCurrent = GL.makeContextCurrentOfPage; });
            }
            ContextKeptCurrent(const ContextKeptCurrent&) = delete;
            ContextKeptCurrent& operator=(const ContextKeptCurrent&) = delete;
        };

    }  // namespace

    TEST(WebGlBlockTextureTest, TheBlocksOfACookedPictureDrawAsThePictureInEveryFormatOfTheContext) {
        WithWebGlBackend(kBlockFrameSide, kBlockFrameSide, [](WebGlRendererBackend& backend) {
            const auto samples = [&backend](TextureBlockFormat format) { return backend.SamplesBlockFormat(format); };
            const auto upload = [&backend](PoolString path, const TextureImage& image) { return Upload(backend, path, image); };
            const auto draw = [&backend](ITexture& texture, float side) { return DrawCorner(backend, texture, side); };
            ExpectBlockFormatsDraw({backend, samples, upload, draw}, kPicture, kFlatPicture);
        });
    }

    // The loader asks the context for its format, and a context made again reads the file again in the format of that one
    TEST(WebGlBlockTextureTest, ALoadedCookedFileIsABlockTextureAlsoInARemadeContext) {
        EngineEnvironment::EnsureCoreServices();
        SDLMainWindow window;
        ASSERT_TRUE(window.Initialize("config/SDLWindowConfig.xml"));
        const IntrusivePtr<WebGlRendererBackend> backend = New<WebGlRendererBackend>();
        ASSERT_TRUE(backend->Initialize(window));
        ASSERT_TRUE(SDL_SetWindowSize(window.GetSDLWindow(), static_cast<int>(kBlockFrameSide), static_cast<int>(kBlockFrameSide)));
        ASSERT_TRUE(backend->GetSampledBlockFormat().has_value());
        ResourceManager& resources = CoreManager::GetResourceManager();
        {
            const ActiveWebGlRenderer active(*backend);
            const ResourceHandle<ITexture> texture = resources.Load<ITexture>(kPicture);
            ASSERT_TRUE(texture);
            ASSERT_EQ(texture->GetState(), ResourceState::Loaded);
            const uint64_t blockBytes = BlockImage::ChainBytes(kBlockFrameSide, kBlockFrameSide, texture->GetMipLevelCount());
            EXPECT_EQ(texture->GetMemoryUsage(), blockBytes);

            // As on Android after a pause
            const void* before = texture->GetNativeHandle();
            {
                const ContextKeptCurrent kept;
                SDLEvents::RenderDeviceResetEvent::Emit(false);
            }
            ASSERT_NE(texture->GetNativeHandle(), nullptr);
            EXPECT_NE(texture->GetNativeHandle(), before);
            EXPECT_EQ(texture->GetMemoryUsage(), blockBytes);

            const PoolString path = PoolString::Intern(kPicture);
            const auto rgba = ReadTextureImage(path, {TextureMips::Full(), false, std::nullopt});
            ASSERT_TRUE(rgba.has_value()) << rgba.error().c_str();
            const IntrusivePtr<ITexture> reference = Upload(*backend, path, *rgba);
            ASSERT_TRUE(reference);
            const PixelBuffer expected = DrawCorner(*backend, *reference, static_cast<float>(kBlockFrameSide));
            ExpectFramesNear(DrawCorner(*backend, *texture.Get(), static_cast<float>(kBlockFrameSide)), expected, kBlockFrameSide);
        }
        resources.Evict(kPicture);
        ExpectNoGlError();
        backend->Destroy();
        window.Destroy();
    }

}  // namespace BECore::Tests
