#include <BECore/Application/CommandLine.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/GpuBlockCases.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/ScopedActiveRenderer.h>
#include <Common/ScopedContentMount.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreWebGl/WebGlTexture.h>
#include <Events/SDLEvents.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_video.h>
#include <WebGl/WebGlTestSupport.h>

namespace BECore::Tests {

    namespace {

        // Where CMakeLists.txt preloads CookedSample/
        constexpr const char* kPicture = "/cooked_sample/picture.png";
        const Color kBackground{10, 20, 30, 255};

        PixelBuffer DrawCorner(WebGlRendererBackend& backend, ITexture& texture, float side) {
            return CaptureFrame(backend, kBackground, [&] { backend.DrawTexture(texture, nullptr, 0.0f, 0.0f, side, side); });
        }

    }  // namespace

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
            const ScopedContentMount mount(Path(kPicture).Parent());
            const ScopedActiveRenderer active(*backend);
            const ResourceHandle<ITexture> texture = resources.Load<ITexture>(kPicture);
            ASSERT_TRUE(texture);
            ASSERT_EQ(texture->GetState(), ResourceState::Loaded);
            const uint64_t blockBytes = BlockImage::ChainBytes(kBlockFrameSide, kBlockFrameSide, texture->GetMipLevelCount());
            EXPECT_EQ(texture->GetMemoryUsage(), blockBytes);

            // As on Android after a pause
            const void* before = texture->GetNativeHandle();
            SDLEvents::RenderDeviceResetEvent::Emit(false);
            ASSERT_NE(texture->GetNativeHandle(), nullptr);
            EXPECT_NE(texture->GetNativeHandle(), before);
            EXPECT_EQ(texture->GetMemoryUsage(), blockBytes);

            const PoolString path = PoolString::Intern(kPicture);
            const auto rgba = ReadTextureImage(path, {TextureMips::Full(), false, std::nullopt});
            ASSERT_TRUE(rgba.has_value()) << rgba.error().c_str();
            const IntrusivePtr<ITexture> reference = GpuBackend::CreateFileTexture(*backend, path, *rgba);
            ASSERT_TRUE(reference);
            const PixelBuffer expected = DrawCorner(*backend, *reference, static_cast<float>(kBlockFrameSide));
            ExpectFramesNear(DrawCorner(*backend, *texture.Get(), static_cast<float>(kBlockFrameSide)), expected, kBlockFrameSide);
        }
        resources.Evict(kPicture);
        ExpectNoGlError();
        backend->Destroy();
        window.Destroy();
    }

    // The lose check takes the context as SDL does on Android: the reset finds a context current that is not the backend's, and its own gone
    TEST(WebGlBlockTextureTest, AContextTheLoseCheckTookIsMadeAgainAndDraws) {
        EngineEnvironment::EnsureCoreServices();
        SDLMainWindow window;
        ASSERT_TRUE(window.Initialize("config/SDLWindowConfig.xml"));
        const IntrusivePtr<WebGlRendererBackend> backend = New<WebGlRendererBackend>();
        CommandLine& commandLine = CoreManager::GetCommandLine();
        const Vector<String> arguments(commandLine.GetArguments().begin(), commandLine.GetArguments().end());
        commandLine.Set(Vector<String>{"--webgl-lose-context=1"});
        const bool started = backend->Initialize(window);
        commandLine.Set(arguments);
        ASSERT_TRUE(started);
        ASSERT_TRUE(SDL_SetWindowSize(window.GetSDLWindow(), static_cast<int>(kBlockFrameSide), static_cast<int>(kBlockFrameSide)));

        // The first presented frame takes the context away and queues the reset
        CaptureFrame(*backend, kBackground, [] {});
        bool reset = false;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_RENDER_DEVICE_RESET) {
                SDLEvents::RenderDeviceResetEvent::Emit(false);
                reset = true;
            }
        }
        ASSERT_TRUE(reset);

        const Color fill{200, 60, 20, 255};
        const PixelBuffer image = CaptureFrame(*backend, kBackground, [&] { backend->DrawFilledRect(0.0f, 0.0f, kBlockFrameSide / 2.0f, kBlockFrameSide / 2.0f, fill); });
        ExpectPixel(image, 1, 1, fill);
        ExpectPixel(image, kBlockFrameSide - 1, kBlockFrameSide - 1, kBackground);
        ExpectNoGlError();
        backend->Destroy();
        window.Destroy();
    }

}  // namespace BECore::Tests
