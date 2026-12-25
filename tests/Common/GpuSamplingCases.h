#pragma once

// The sampling cases of IGpuDevice::SetTexture(): wrap modes and anisotropy. The tests of the GPU backends call them, so they expect the
// same pixels of each: every case takes a started backend with a back buffer of GpuSampling::kWidth x kHeight.

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/TextureSampling.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Common/FrameCapture.h>
#include <Common/GpuQuads.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuSampling {

    inline constexpr uint32_t kWidth = 64;
    inline constexpr uint32_t kHeight = 48;

    // The picture of the wrap cases is kSide x kSide texels, each of another colour, and a quad shows kTiles of it along each axis, from
    // the UV -1 on. An odd number of pixels per texel puts a pixel centre on every texel centre, so a pixel shows one texel unmixed
    inline constexpr uint32_t kSide = 2;
    inline constexpr uint32_t kTiles = 3;
    inline constexpr uint32_t kPixelsPerTexel = 5;
    inline constexpr uint32_t kQuadSide = kTiles * kSide * kPixelsPerTexel;
    inline const Array<Color, kSide * kSide> kTexels{Color{255, 0, 0, 255}, Color{0, 255, 0, 255}, Color{0, 0, 255, 255}, Color{255, 255, 0, 255}};
    inline const Color kBackground{40, 90, 200, 255};

    /// Draws textured quads through the device with the pipeline of the 2D path, so that a case names the UVs and the sampling of each
    struct Painter {
        explicit Painter(IRenderer& backend) : device(backend.GetGpuDevice()) {
            if (!device) {
                ADD_FAILURE() << "the backend has no GPU device";
                return;
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device->CreatePipeline(GpuPainter2D::MakePipelineDesc(BlendMode::Alpha));
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
            if (made) {
                pipeline = std::move(*made);
            }
        }

        /// Opens a pass over the back buffer, or over @p target, that the quads of Draw() go into
        void BeginPass(IRenderTarget* target = nullptr) const {
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            pass.target = target;
            device->BeginPass(pass);
            device->SetPipeline(*pipeline);
            const uint32_t width = target ? target->GetWidth() : kWidth;
            const uint32_t height = target ? target->GetHeight() : kHeight;
            const Draw2DConstants constants = GpuPainter2D::MakeConstants(width, height, true);
            device->SetConstants(ConstantsSlot::Frame, BytesOf(constants));
        }

        /// The texture of slot 0, as bound, over @p pixels with the UVs of @p uvs (the corner, then the extent)
        void Draw(const Rect& pixels, const Rect& uvs) const {
            const Color white{255, 255, 255, 255};
            const Array<GeometryVertex, 4> vertices{GeometryVertex{pixels.x, pixels.y, white, uvs.x, uvs.y}, GeometryVertex{pixels.x + pixels.w, pixels.y, white, uvs.x + uvs.w, uvs.y},
                                                    GeometryVertex{pixels.x + pixels.w, pixels.y + pixels.h, white, uvs.x + uvs.w, uvs.y + uvs.h},
                                                    GeometryVertex{pixels.x, pixels.y + pixels.h, white, uvs.x, uvs.y + uvs.h}};
            const Array<uint32_t, 6> indices{0, 1, 2, 0, 2, 3};
            device->SetFrameGeometry({reinterpret_cast<const std::byte*>(vertices.data()), vertices.size() * sizeof(GeometryVertex)}, indices);
            device->DrawIndexed(static_cast<uint32_t>(indices.size()), 0, 0);
        }

        /// The wrap picture, kTiles of it along each axis, over the square at (@p left, 0)
        void DrawTiles(uint32_t left) const {
            constexpr float kFirstUv = -1.0f;
            Draw(Rect{static_cast<float>(left), 0.0f, kQuadSide, kQuadSide}, Rect{kFirstUv, kFirstUv, kTiles, kTiles});
        }

        IGpuDevice* device = nullptr;
        IntrusivePtr<IGpuPipeline> pipeline;
    };

    inline IntrusivePtr<ITexture> MakeTexelPicture(IRenderer& backend) {
        Array<uint8_t, kSide * kSide * kPixelChannels> pixels{};
        for (size_t i = 0; i < kTexels.size(); ++i) {
            const Array<uint8_t, kPixelChannels> texel{kTexels[i].r, kTexels[i].g, kTexels[i].b, kTexels[i].a};
            std::copy(texel.begin(), texel.end(), pixels.begin() + i * kPixelChannels);
        }
        return backend.CreateTexture(pixels.data(), kSide, kSide, TextureMips::None());
    }

    /// The texel of an axis that the @p texel of the tile @p tile (0 for UVs of 0 to 1) shows under @p wrap
    inline uint32_t WrappedTexel(int tile, uint32_t texel, TextureWrap wrap) {
        if (tile == 0 || wrap == TextureWrap::Repeat) {
            return texel;
        }
        if (wrap == TextureWrap::Mirror) {
            return tile % 2 != 0 ? kSide - 1 - texel : texel;
        }
        return tile < 0 ? 0 : kSide - 1;
    }

    /// A pixel per texel of every tile of the square that Painter::DrawTiles() drew at (@p left, 0)
    inline void ExpectTiles(const PixelBuffer& image, uint32_t left, const TextureWrapping& wrap) {
        constexpr uint32_t kAlong = kTiles * kSide;
        for (uint32_t row = 0; row < kAlong; ++row) {
            for (uint32_t column = 0; column < kAlong; ++column) {
                const uint32_t u = WrappedTexel(static_cast<int>(column / kSide) - 1, column % kSide, wrap.u);
                const uint32_t v = WrappedTexel(static_cast<int>(row / kSide) - 1, row % kSide, wrap.v);
                const uint32_t x = left + column * kPixelsPerTexel + kPixelsPerTexel / 2;
                const uint32_t y = row * kPixelsPerTexel + kPixelsPerTexel / 2;
                ExpectPixel(image, x, y, kTexels[v * kSide + u]);
            }
        }
    }

    inline void ExpectEachWrapModeToShowItsTexelsPastTheEdges(IRenderer& backend) {
        const Painter painter(backend);
        const IntrusivePtr<ITexture> picture = MakeTexelPicture(backend);
        ASSERT_TRUE(painter.pipeline && picture);
        using enum TextureWrap;
        // The last one sets the axes apart, as a road does
        for (const TextureWrapping wrap : {TextureWrapping{Clamp, Clamp}, TextureWrapping{Repeat, Repeat}, TextureWrapping{Mirror, Mirror}, TextureWrapping{Repeat, Clamp}}) {
            SCOPED_TRACE(::testing::Message() << "wrap U " << EnumUtils<TextureWrap>::ToString(wrap.u).data() << ", V " << EnumUtils<TextureWrap>::ToString(wrap.v).data());
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.BeginPass();
                painter.device->SetTexture(0, *picture, TextureSampling{wrap});
                painter.DrawTiles(0);
                painter.device->EndPass();
            });
            ExpectTiles(image, 0, wrap);
        }
    }

    inline void ExpectASamplingToEndWithItsBinding(IRenderer& backend) {
        const Painter painter(backend);
        const IntrusivePtr<ITexture> picture = MakeTexelPicture(backend);
        ASSERT_TRUE(painter.pipeline && picture);
        const TextureWrapping repeat{TextureWrap::Repeat, TextureWrap::Repeat};
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            painter.BeginPass();
            painter.device->SetTexture(0, *picture, TextureSampling{repeat});
            painter.DrawTiles(0);
            painter.device->SetTexture(0, *picture);
            painter.DrawTiles(kWidth - kQuadSide);
            painter.device->EndPass();
        });
        ExpectTiles(image, 0, repeat);
        ExpectTiles(image, kWidth - kQuadSide, TextureWrapping{});
    }

    inline void ExpectATargetTextureToClampInASlotThatRepeated(IRenderer& backend) {
        const Painter painter(backend);
        const IntrusivePtr<ITexture> picture = MakeTexelPicture(backend);
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kSide, kSide);
        ASSERT_TRUE(painter.pipeline && picture && target);
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            painter.BeginPass(target.Get());
            painter.device->SetTexture(0, *picture);
            painter.Draw(Rect{0.0f, 0.0f, kSide, kSide}, Rect{0.0f, 0.0f, 1.0f, 1.0f});
            painter.device->EndPass();
            painter.BeginPass();
            painter.device->SetTexture(0, *picture, TextureSampling{{TextureWrap::Repeat, TextureWrap::Repeat}});
            painter.device->SetTargetTexture(0, *target);
            painter.DrawTiles(0);
            painter.device->EndPass();
        });
        ExpectTiles(image, 0, TextureWrapping{});
    }

    /// The difference between the brightest and the darkest red of the pixels of the row @p y left of @p width
    inline int RowContrast(const PixelBuffer& image, uint32_t y, uint32_t width) {
        if (width > image.width || y >= image.height) {
            ADD_FAILURE() << "no row " << y << " of " << width << " pixels in an image of " << image.width << " x " << image.height;
            return 0;
        }
        int darkest = 255;
        int brightest = 0;
        for (uint32_t x = 0; x < width; ++x) {
            const int red = image.rgba[(size_t{y} * image.width + x) * kPixelChannels];
            darkest = std::min(darkest, red);
            brightest = std::max(brightest, red);
        }
        return brightest - darkest;
    }

    /// Stripes along U on a quad squeezed along V: without anisotropy the mip level follows the squeezed axis and greys the stripes out
    inline void ExpectAnisotropyToKeepTheStripesOfASqueezedQuad(IRenderer& backend) {
        const Painter painter(backend);
        constexpr uint32_t kStripedSide = 64;
        constexpr uint32_t kStripeWidth = 4;
        Vector<uint8_t> pixels(size_t{kStripedSide} * kStripedSide * kPixelChannels, 255);
        for (size_t texel = 0; texel < size_t{kStripedSide} * kStripedSide; ++texel) {
            if ((texel % kStripedSide / kStripeWidth) % 2 != 0) {
                std::fill_n(pixels.begin() + texel * kPixelChannels, 3, uint8_t{0});
            }
        }
        const IntrusivePtr<ITexture> stripes = backend.CreateTexture(pixels.data(), kStripedSide, kStripedSide);
        ASSERT_TRUE(painter.pipeline && stripes);
        EXPECT_GE(painter.device->GetMaxAnisotropy(), 1u);
        EXPECT_LE(painter.device->GetMaxAnisotropy(), kMaxTextureAnisotropy);

        // A texel per pixel along U and kSqueeze of them along V
        constexpr uint32_t kQuadWidth = 32;
        constexpr uint32_t kQuadHeight = kHeight / 3;
        constexpr float kSqueeze = 16.0f;
        const Rect uvs{0.0f, 0.0f, static_cast<float>(kQuadWidth) / kStripedSide, kSqueeze * kQuadHeight / kStripedSide};
        // Off, the most, and more than any device has, which is lowered
        const Array<uint32_t, 3> levels{1, kMaxTextureAnisotropy, 1000};
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            painter.BeginPass();
            for (size_t i = 0; i < levels.size(); ++i) {
                painter.device->SetTexture(0, *stripes, TextureSampling{{}, levels[i]});
                painter.Draw(Rect{0.0f, static_cast<float>(i * kQuadHeight), kQuadWidth, kQuadHeight}, uvs);
            }
            painter.device->EndPass();
        });
        if (painter.device->GetMaxAnisotropy() == 1) {
            return;
        }
        // Far past any difference between drivers, far below the 255 of sharp stripes
        constexpr int kClearlySharper = 64;
        const int without = RowContrast(image, kQuadHeight / 2, kQuadWidth);
        EXPECT_GT(RowContrast(image, kQuadHeight + kQuadHeight / 2, kQuadWidth), without + kClearlySharper);
        EXPECT_GT(RowContrast(image, 2 * kQuadHeight + kQuadHeight / 2, kQuadWidth), without + kClearlySharper);
    }

}  // namespace BECore::Tests::GpuSampling
