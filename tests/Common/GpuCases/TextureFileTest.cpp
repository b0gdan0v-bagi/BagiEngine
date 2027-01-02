#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Resource/DataTexturePath.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/ScopedActiveRenderer.h>
#include <Common/ScopedContentMount.h>
#include <Common/Wait.h>
#include <CoreSDL/SDLScreenshot.h>

// Texture files through the loader of each backend. A case loads through a ResourceManager of its own: its textures go before the backend does

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 32;
        constexpr uint32_t kTextureWidth = 8;
        constexpr uint32_t kTextureHeight = 4;
        constexpr uint32_t kLevels = 4;
        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};
        const Color kGreen{0, 255, 0, 255};
        constexpr uint32_t kNewSide = 4;
        constexpr uint32_t kNewLevels = 3;

        String WritePng(const TestTempFolder& folder, const char* name, const Color& color = kRed, uint32_t width = kTextureWidth, uint32_t height = kTextureHeight) {
            PixelBuffer image;
            image.width = width;
            image.height = height;
            for (uint32_t pixel = 0; pixel < width * height; ++pixel) {
                image.rgba.insert(image.rgba.end(), {color.r, color.g, color.b, color.a});
            }
            const std::expected<PngImage, String> png = EncodePng(image, 0);
            if (!png) {
                ADD_FAILURE() << png.error().c_str();
                return {};
            }
            return folder.Write(name, String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        }

        PixelBuffer DrawAndRead(IRenderer& renderer, ITexture& texture) {
            return CaptureFrame(renderer, kBackground, [&renderer, &texture] { renderer.DrawTexture(texture, nullptr, 0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide)); });
        }

    }  // namespace

    TEST(BE_GPU_SUITE(TextureFileTest), AFileLoadedThroughTheResourceManagerHasItsPixelsAndTheMipsItsFileAsksFor) {
        EngineEnvironment::EnsureCoreServices();
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const ScopedActiveRenderer active(renderer);
            const TestTempFolder folder("gpu_texture_file");
            const ScopedContentMount mount(folder.Root());
            const String whole = WritePng(folder, "whole.png");
            const String flat = WritePng(folder, "flat.png");
            const String missing = folder.PathOf("missing.png");
            SpriteEntry optOut;
            optOut.name = "GpuTextureOptOut"_intern;
            optOut.texturePath = PoolString::Intern(flat);
            optOut.mipmaps = false;
            CoreManager::GetTextureLibrary().AddOrUpdate(optOut);
            {
                ResourceManager resources;
                resources.RegisterLoader(GpuBackend::MakeTextureLoader());
                const ResourceHandle<ITexture> texture = resources.Load<ITexture>(whole.c_str());
                const ResourceHandle<ITexture> single = resources.Load<ITexture>(flat.c_str());
                const ResourceHandle<ITexture> absent = resources.Load<ITexture>(missing.c_str());
                ASSERT_TRUE(texture && single && absent);
                EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
                EXPECT_EQ(texture->GetPath(), PoolString::Intern(whole));
                EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kTextureWidth));
                EXPECT_FLOAT_EQ(texture->GetHeight(), static_cast<float>(kTextureHeight));
                EXPECT_EQ(texture->GetMipLevelCount(), kLevels);
                EXPECT_EQ(single->GetMipLevelCount(), 1u);

                EXPECT_EQ(absent->GetState(), ResourceState::Failed);
                EXPECT_EQ(absent->GetPath(), PoolString::Intern(missing));
                EXPECT_EQ(absent->GetNativeHandle(), nullptr);
                EXPECT_EQ(absent->GetMemoryUsage(), 0u);
                renderer.TakeRenderCounters();
                const PixelBuffer image = CaptureFrame(renderer, kBackground, [&] {
                    renderer.DrawTexture(*absent, nullptr, 0.0f, 0.0f, 4.0f, 4.0f);
                    renderer.DrawTexture(*texture.Get(), nullptr, 8.0f, 8.0f, 4.0f, 4.0f);
                });
                EXPECT_EQ(renderer.TakeRenderCounters().drawCalls, 1u) << "the loaded texture alone is drawn";
                ExpectPixel(image, 2, 2, kBackground);
                ExpectPixel(image, 10, 10, kRed);
            }
            CoreManager::GetTextureLibrary().Remove(optOut.name);
        });
    }

    TEST(BE_GPU_SUITE(TextureFileTest), AFileLoadedAsDataIsSampledAsItsBytesAreBesideItsColourTexture) {
        EngineEnvironment::EnsureCoreServices();
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const ScopedActiveRenderer active(renderer);
            const TestTempFolder folder("gpu_data_texture");
            const ScopedContentMount mount(folder.Root());
            // A mid grey, where decoding the bytes as sRGB moves them furthest
            const Color grey{128, 128, 128, 255};
            const String path = WritePng(folder, "grey.png", grey);
            ResourceManager resources;
            resources.RegisterLoader(GpuBackend::MakeTextureLoader());

            const ResourceHandle<ITexture> colour = resources.Load<ITexture>(path.c_str());
            const ResourceHandle<ITexture> data = resources.Load<ITexture>(DataTexturePath(path).c_str());

            ASSERT_TRUE(colour && data);
            ASSERT_EQ(data->GetState(), ResourceState::Loaded);
            EXPECT_NE(colour.Get(), data.Get());
            EXPECT_EQ(data->GetMipLevelCount(), kLevels);
            Vector<uint8_t> pixels;
            for (uint32_t pixel = 0; pixel < kTextureWidth * kTextureHeight; ++pixel) {
                pixels.insert(pixels.end(), {grey.r, grey.g, grey.b, grey.a});
            }
            const IntrusivePtr<ITexture> numbers = renderer.CreateDataTexture(pixels.data(), kTextureWidth, kTextureHeight);
            ASSERT_TRUE(numbers);
            const PixelBuffer expected = DrawAndRead(renderer, *numbers);
            const PixelBuffer drawn = DrawAndRead(renderer, *data.Get());
            EXPECT_EQ(drawn.rgba, expected.rgba);
            ExpectPixel(DrawAndRead(renderer, *colour.Get()), kSide / 2, kSide / 2, grey);
        });
    }

    TEST(BE_GPU_SUITE(TextureFileTest), ARequestedFileIsUploadedByUpdateWithItsMipsAndDrawn) {
        EngineEnvironment::EnsureCoreServices();
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const ScopedActiveRenderer active(renderer);
            const TestTempFolder folder("gpu_requested_texture");
            const ScopedContentMount mount(folder.Root());
            const String path = WritePng(folder, "requested.png");
            ResourceManager resources;
            resources.RegisterLoader(GpuBackend::MakeTextureLoader());

            // A single-thread page decodes only in a frame of the tasks, which updates the scenes too
            EngineEnvironment::UseSceneManager(New<SceneManager>());
            const AsyncHandle<ITexture> handle = resources.Request<ITexture>(path.c_str());
            const bool delivered = WaitUntil([&resources] {
                EngineEnvironment::UpdateGame(FrameKind::Running);
                resources.Update();
                return resources.GetPendingCount() == 0;
            });
            EngineEnvironment::UseSceneManager({});

            ASSERT_TRUE(delivered);
            ASSERT_TRUE(handle.IsReady());
            EXPECT_EQ(handle.Get()->GetMipLevelCount(), kLevels);
            ExpectPixel(DrawAndRead(renderer, *handle.Get()), kSide / 2, kSide / 2, kRed);
        });
    }

    TEST(BE_GPU_SUITE(TextureFileTest), AReloadedFileIsDrawnByTheSameHandle) {
        EngineEnvironment::EnsureCoreServices();
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const ScopedActiveRenderer active(renderer);
            const TestTempFolder folder("gpu_reloaded_texture");
            const ScopedContentMount mount(folder.Root());
            const String path = WritePng(folder, "picture.png");
            const String broken = folder.Write("broken.png", "not a picture");
            ResourceManager resources;
            resources.RegisterLoader(GpuBackend::MakeTextureLoader());
            const ResourceHandle<ITexture> texture = resources.Load<ITexture>(path.c_str());
            const ResourceHandle<ITexture> failed = resources.Load<ITexture>(broken.c_str());
            ASSERT_TRUE(texture);
            ASSERT_TRUE(failed);
            ASSERT_EQ(failed->GetState(), ResourceState::Failed);
            ExpectPixel(DrawAndRead(renderer, *texture.Get()), kSide / 2, kSide / 2, kRed);

            WritePng(folder, "picture.png", kGreen, kNewSide, kNewSide);
            WritePng(folder, "broken.png", kGreen, kNewSide, kNewSide);
            ASSERT_TRUE(resources.ReloadTexture(PoolString::Intern(path)).value_or(false));
            ASSERT_TRUE(resources.ReloadTexture(PoolString::Intern(broken)).value_or(false));
            resources.Update();

            EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
            EXPECT_EQ(texture->GetMipLevelCount(), kNewLevels);
            ExpectPixel(DrawAndRead(renderer, *texture.Get()), kSide / 2, kSide / 2, kGreen);
            EXPECT_EQ(failed->GetState(), ResourceState::Loaded);
            ExpectPixel(DrawAndRead(renderer, *failed.Get()), kSide / 2, kSide / 2, kGreen);
        });
    }

    TEST(BE_GPU_SUITE(TextureFileTest), TheBlocksOfACookedPictureDrawAsThePictureInEveryFormatOfTheDevice) {
        EngineEnvironment::EnsureCoreServices();
        GpuBackend::ForEach(kBlockFrameSide, kBlockFrameSide, [](IRenderer& renderer) {
            const TestTempFolder folder("gpu_cooked_blocks");
            const BlockPictures pictures = GpuBackend::MakeBlockPictures(folder);
            const ScopedContentMount mount(Path(pictures.picture).Parent());  // a page has its pictures in a folder of its own
            const auto samples = [&renderer](TextureBlockFormat format) { return GpuBackend::SamplesBlockFormat(renderer, format); };
            const auto upload = [&renderer](PoolString path, const TextureImage& image) { return GpuBackend::CreateFileTexture(renderer, path, image); };
            const auto draw = [&renderer](ITexture& texture, float side) { return CaptureFrame(renderer, kBackground, [&] { renderer.DrawTexture(texture, nullptr, 0.0f, 0.0f, side, side); }); };
            ExpectBlockFormatsDraw({renderer, samples, upload, draw}, pictures.picture, pictures.flat);
        });
    }

    TEST(BE_GPU_SUITE(TextureFileTest), ACookedFileIsLoadedAsBlocksOfThePreferredFormat) {
        EngineEnvironment::EnsureCoreServices();
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const ScopedActiveRenderer active(renderer);
            const TestTempFolder folder("gpu_cooked_texture");
            const BlockPictures pictures = GpuBackend::MakeBlockPictures(folder);
            const ScopedContentMount mount(Path(pictures.picture).Parent());  // a page has its pictures in a folder of its own
            ASSERT_TRUE(GpuBackend::SampledBlockFormat(renderer).has_value());
            ResourceManager resources;
            resources.RegisterLoader(GpuBackend::MakeTextureLoader());

            const ResourceHandle<ITexture> texture = resources.Load<ITexture>(pictures.picture.c_str());

            ASSERT_TRUE(texture);
            ASSERT_EQ(texture->GetState(), ResourceState::Loaded);
            EXPECT_EQ(texture->GetWidth(), static_cast<float>(kBlockFrameSide));
            const uint32_t levels = texture->GetMipLevelCount();
            EXPECT_EQ(texture->GetMemoryUsage(), BlockImage::ChainBytes(kBlockFrameSide, kBlockFrameSide, levels));
            static_cast<void>(DrawAndRead(renderer, *texture.Get()));
        });
    }

}  // namespace BECore::Tests
