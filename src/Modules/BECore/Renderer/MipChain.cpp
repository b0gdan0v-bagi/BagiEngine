#include "MipChain.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        constexpr size_t kColorChannels = 3;
        constexpr size_t kAlphaChannel = 3;
        constexpr size_t kByteValues = 256;
        constexpr uint32_t kLinearMax = std::numeric_limits<uint16_t>::max();
        // A side halved and rounded down covers at most this many texels of the level before (3 texels shrunk to 1)
        constexpr uint32_t kMaxTaps = 3;
        // A ratio of exactly a power of two comes out of texture coordinates a rounding error below it
        constexpr float kLevelSlack = 1.0001f;
        // The texels per pixel level 1 starts at
        constexpr float kFirstLevelRatio = 2.0f;
        // The squares of ChooseTriangleLevel() are a few ulps off the ratio they stand for; a triangle this much (in the squares) under the
        // edge of level 1 is on level 0 whichever way the float rounding goes
        constexpr float kSquareMargin = 1.001f;

        // The derivatives of the texels (in units of the texture) along the axes of the positions of a triangle, and the determinant of its
        // edges: the numerators and the divisor of MipChain::TexelsPerPixel()
        struct TexelRates {
            float alongXu = 0.0f;
            float alongXv = 0.0f;
            float alongYu = 0.0f;
            float alongYv = 0.0f;
            float determinant = 0.0f;
        };

        TexelRates MakeTexelRates(const GeometryVertex& a, const GeometryVertex& b, const GeometryVertex& c, float textureWidth, float textureHeight) {
            const float x1 = b.x - a.x;
            const float y1 = b.y - a.y;
            const float x2 = c.x - a.x;
            const float y2 = c.y - a.y;
            const float u1 = (b.u - a.u) * textureWidth;
            const float v1 = (b.v - a.v) * textureHeight;
            const float u2 = (c.u - a.u) * textureWidth;
            const float v2 = (c.v - a.v) * textureHeight;
            return {u1 * y2 - u2 * y1, v1 * y2 - v2 * y1, u2 * x1 - u1 * x2, v2 * x1 - v1 * x2, x1 * y2 - x2 * y1};
        }

        // Both ways of the sRGB curve as tables, because a pow per texel is too slow for a large file. Linear light is kept in 16 bits,
        // fine enough that every byte comes back from its own value.
        struct SrgbTables {
            Array<uint16_t, kByteValues> toLinear{};
            Array<uint8_t, kLinearMax + 1> toSrgb{};

            SrgbTables() {
                for (size_t value = 0; value < toLinear.size(); ++value) {
                    toLinear[value] = static_cast<uint16_t>(std::lround(SrgbToLinear(static_cast<uint8_t>(value)) * static_cast<float>(kLinearMax)));
                }
                for (size_t value = 0; value < toSrgb.size(); ++value) {
                    toSrgb[value] = LinearToSrgb(static_cast<float>(value) / static_cast<float>(kLinearMax));
                }
            }
        };

        const SrgbTables& GetSrgbTables() {
            static const SrgbTables tables;
            return tables;
        }

        uint64_t DivideRounded(uint64_t sum, uint64_t count) {
            return (sum + count / 2) / count;
        }

        // The texels of the level before that one texel covers along one axis, each weighted by the length covered in units of 1 / destination
        // side, so the weights of a texel add up to the source side
        struct Taps {
            uint32_t first = 0;
            uint32_t count = 0;
            Array<uint32_t, kMaxTaps> weights{};
        };

        Taps CoveredTexels(uint32_t index, uint32_t sourceSide, uint32_t side) {
            const uint64_t begin = static_cast<uint64_t>(index) * sourceSide;
            const uint64_t end = begin + sourceSide;
            Taps taps;
            taps.first = static_cast<uint32_t>(begin / side);
            for (uint64_t texel = taps.first; texel * side < end; ++texel) {
                taps.weights[taps.count++] = static_cast<uint32_t>(std::min(end, (texel + 1) * side) - std::max(begin, texel * side));
            }
            return taps;
        }

        // Calls @p average once per texel of the smaller level, in row order, with where it goes and a visitor of the texels it covers, which
        // gets each with its weight; the weights of a texel add up to sourceWidth * sourceHeight
        template <typename TAverage>
        void BoxFilter(const uint8_t* source, uint32_t sourceWidth, uint32_t sourceHeight, uint8_t* destination, uint32_t width, uint32_t height, TAverage average) {
            const ScratchScope scope;
            ArenaVector<Taps> columns(width);
            for (uint32_t x = 0; x < width; ++x) {
                columns[x] = CoveredTexels(x, sourceWidth, width);
            }
            for (uint32_t y = 0; y < height; ++y) {
                const Taps row = CoveredTexels(y, sourceHeight, height);
                for (const Taps& column : columns) {
                    average(destination, [&](auto&& tap) {
                        for (uint32_t j = 0; j < row.count; ++j) {
                            const uint8_t* texel = source + (static_cast<size_t>(row.first + j) * sourceWidth + column.first) * MipChain::kTexelBytes;
                            for (uint32_t i = 0; i < column.count; ++i, texel += MipChain::kTexelBytes) {
                                tap(texel, static_cast<uint64_t>(row.weights[j]) * column.weights[i]);
                            }
                        }
                    });
                    destination += MipChain::kTexelBytes;
                }
            }
        }

        void DownsampleColor(const uint8_t* source, uint32_t sourceWidth, uint32_t sourceHeight, uint8_t* destination, uint32_t width, uint32_t height) {
            const SrgbTables& tables = GetSrgbTables();
            const uint64_t area = static_cast<uint64_t>(sourceWidth) * sourceHeight;
            BoxFilter(source, sourceWidth, sourceHeight, destination, width, height, [&](uint8_t* result, auto&& covered) {
                uint64_t alpha = 0;
                Array<uint64_t, kColorChannels> visible{};  // weighted by alpha
                Array<uint64_t, kColorChannels> plain{};    // the colour of a texel that covers nothing visible
                covered([&](const uint8_t* texel, uint64_t weight) {
                    const uint64_t seen = weight * texel[kAlphaChannel];
                    alpha += seen;
                    for (size_t channel = 0; channel < kColorChannels; ++channel) {
                        const uint64_t linear = tables.toLinear[texel[channel]];
                        visible[channel] += seen * linear;
                        plain[channel] += weight * linear;
                    }
                });
                for (size_t channel = 0; channel < kColorChannels; ++channel) {
                    result[channel] = tables.toSrgb[alpha > 0 ? DivideRounded(visible[channel], alpha) : DivideRounded(plain[channel], area)];
                }
                result[kAlphaChannel] = static_cast<uint8_t>(DivideRounded(alpha, area));
            });
        }

        void DownsampleData(const uint8_t* source, uint32_t sourceWidth, uint32_t sourceHeight, uint8_t* destination, uint32_t width, uint32_t height) {
            const uint64_t area = static_cast<uint64_t>(sourceWidth) * sourceHeight;
            BoxFilter(source, sourceWidth, sourceHeight, destination, width, height, [&](uint8_t* result, auto&& covered) {
                Array<uint64_t, MipChain::kTexelBytes> sums{};
                covered([&](const uint8_t* texel, uint64_t weight) {
                    for (size_t channel = 0; channel < sums.size(); ++channel) {
                        sums[channel] += weight * texel[channel];
                    }
                });
                for (size_t channel = 0; channel < sums.size(); ++channel) {
                    result[channel] = static_cast<uint8_t>(DivideRounded(sums[channel], area));
                }
            });
        }

        // A texel without alpha takes the colour of the neighbours that have some, so a bilinear tap across an edge of straight alpha mixes
        // in no colour that was never visible. Works in place: it writes only texels without alpha and reads only those with it.
        void BleedIntoTransparent(uint8_t* pixels, uint32_t width, uint32_t height) {
            const SrgbTables& tables = GetSrgbTables();
            uint8_t* texel = pixels;
            for (uint32_t y = 0; y < height; ++y) {
                for (uint32_t x = 0; x < width; ++x, texel += MipChain::kTexelBytes) {
                    if (texel[kAlphaChannel] != 0) {
                        continue;
                    }
                    uint64_t alpha = 0;
                    Array<uint64_t, kColorChannels> visible{};
                    for (uint32_t row = y > 0 ? y - 1 : 0; row < std::min(y + 2, height); ++row) {
                        for (uint32_t column = x > 0 ? x - 1 : 0; column < std::min(x + 2, width); ++column) {
                            const uint8_t* neighbour = pixels + (static_cast<size_t>(row) * width + column) * MipChain::kTexelBytes;
                            alpha += neighbour[kAlphaChannel];
                            for (size_t channel = 0; channel < kColorChannels; ++channel) {
                                visible[channel] += static_cast<uint64_t>(neighbour[kAlphaChannel]) * tables.toLinear[neighbour[channel]];
                            }
                        }
                    }
                    if (alpha == 0) {
                        continue;
                    }
                    for (size_t channel = 0; channel < kColorChannels; ++channel) {
                        texel[channel] = tables.toSrgb[DivideRounded(visible[channel], alpha)];
                    }
                }
            }
        }

    }  // namespace

    uint32_t MipChain::CountLevels(uint32_t width, uint32_t height, TextureMips mips) {
        static_assert(std::numeric_limits<uint32_t>::digits <= kMaxLevels, "the bit width of a side is the most levels a chain has");
        const auto sizeLevels = static_cast<uint32_t>(std::bit_width(std::max(width, height)));
        return std::max(std::min(sizeLevels, mips.GetMaxLevels()), 1u);
    }

    uint64_t MipChain::ChainBytes(uint32_t width, uint32_t height, uint32_t levels) {
        uint64_t bytes = 0;
        for (uint32_t level = 0; level < levels; ++level) {
            bytes += static_cast<uint64_t>(LevelSide(width, level)) * LevelSide(height, level) * kTexelBytes;
        }
        return bytes;
    }

    uint32_t MipChain::ChooseLevel(float texelsPerPixel, uint32_t levelCount) {
        const float ratio = texelsPerPixel * kLevelSlack;
        // Written so a NaN stays on level 0
        if (levelCount <= 1 || !(ratio >= kFirstLevelRatio)) {
            return 0;
        }
        return std::min(static_cast<uint32_t>(std::ilogb(ratio)), levelCount - 1);
    }

    float MipChain::TexelsPerPixel(const GeometryVertex& a, const GeometryVertex& b, const GeometryVertex& c, float textureWidth, float textureHeight) {
        const TexelRates rates = MakeTexelRates(a, b, c, textureWidth, textureHeight);
        if (rates.determinant == 0.0f) {
            return 0.0f;
        }
        const float alongX = std::hypot(rates.alongXu, rates.alongXv);
        const float alongY = std::hypot(rates.alongYu, rates.alongYv);
        return std::max(alongX, alongY) / std::abs(rates.determinant);
    }

    uint32_t MipChain::ChooseTriangleLevel(const GeometryVertex& a, const GeometryVertex& b, const GeometryVertex& c, float textureWidth, float textureHeight, uint32_t levelCount) {
        if (levelCount <= 1) {
            return 0;
        }
        const TexelRates rates = MakeTexelRates(a, b, c, textureWidth, textureHeight);
        const float largest = std::max(rates.alongXu * rates.alongXu + rates.alongXv * rates.alongXv, rates.alongYu * rates.alongYu + rates.alongYv * rates.alongYv);
        // ChooseLevel() stays on level 0 below a ratio of kFirstLevelRatio / kLevelSlack, the ratio being the root of `largest` over the determinant
        if (largest * (kLevelSlack * kLevelSlack * kSquareMargin) < kFirstLevelRatio * kFirstLevelRatio * rates.determinant * rates.determinant) {
            return 0;
        }
        return ChooseLevel(TexelsPerPixel(a, b, c, textureWidth, textureHeight), levelCount);
    }

    MipChain::MipChain(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips, TexelContent content)
        : _width(width), _height(height), _levelCount(CountLevels(width, height, mips)), _content(content) {
        if (_levelCount <= 1) {
            return;
        }
        BE_PROFILE_SCOPE("MipChain::Build");
        _pixels.resize(static_cast<size_t>(ChainBytes(width, height, _levelCount) - ChainBytes(width, height, 1)));
        const uint8_t* source = rgba;
        uint8_t* destination = _pixels.data();
        for (uint32_t level = 1; level < _levelCount; ++level) {
            if (content == TexelContent::Data) {
                DownsampleData(source, GetWidth(level - 1), GetHeight(level - 1), destination, GetWidth(level), GetHeight(level));
            } else {
                DownsampleColor(source, GetWidth(level - 1), GetHeight(level - 1), destination, GetWidth(level), GetHeight(level));
                BleedIntoTransparent(destination, GetWidth(level), GetHeight(level));
            }
            source = destination;
            destination += static_cast<size_t>(GetWidth(level)) * GetHeight(level) * kTexelBytes;
        }
    }

    MipChain::MipChain(uint32_t width, uint32_t height, uint32_t levelCount, Vector<uint8_t> levels) : _width(width), _height(height), _levelCount(levelCount), _pixels(std::move(levels)) {
        ASSERT(_levelCount > 0 && _pixels.size() == static_cast<size_t>(ChainBytes(width, height, _levelCount) - ChainBytes(width, height, 1)));
    }

    Span<const uint8_t> MipChain::GetLevel(uint32_t level) const {
        ASSERT(level > 0 && level < _levelCount);
        const uint64_t begin = ChainBytes(_width, _height, level) - ChainBytes(_width, _height, 1);
        const uint64_t size = static_cast<uint64_t>(GetWidth(level)) * GetHeight(level) * kTexelBytes;
        return GetPixels().subspan(static_cast<size_t>(begin), static_cast<size_t>(size));
    }

}  // namespace BECore
