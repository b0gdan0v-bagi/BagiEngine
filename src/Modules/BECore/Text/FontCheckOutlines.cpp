#include <BECore/Text/FontCheckInternal.h>
#include <cmath>

namespace BECore::FontCheckDetail {

    namespace {

        // The header of a glyph: the number of contours and the box
        constexpr size_t kGlyphHeaderSize = 10;

        // The flags of a point of a simple glyph
        constexpr uint8_t kOnCurve = 0x01;
        constexpr uint8_t kShortX = 0x02;
        constexpr uint8_t kShortY = 0x04;
        constexpr uint8_t kRepeat = 0x08;
        constexpr uint8_t kSameX = 0x10;  // the sign of the delta when it is short
        constexpr uint8_t kSameY = 0x20;

        // The flags of a component of a composite glyph
        constexpr uint16_t kArgumentsAreWords = 0x0001;
        constexpr uint16_t kArgumentsAreOffsets = 0x0002;
        constexpr uint16_t kOneScale = 0x0008;
        constexpr uint16_t kMoreComponents = 0x0020;
        constexpr uint16_t kTwoScales = 0x0040;
        constexpr uint16_t kMatrix = 0x0080;
        constexpr float kFixedOne = 16384.0f;

        constexpr uint32_t kMaxCompositeDepth = 16;
        // What the parser does for one composite: a step for each component at any depth and a vertex for each one it copies, again at each level
        constexpr uint64_t kMaxCompositeWork = 1 << 20;
        // The parser keeps a coordinate in 16 bits and casts a transformed one from float
        constexpr float kMaxCoordinate = 32767.0f;

        enum class GlyphState : uint8_t { Unseen, Open, Done };  //-NoStd: the states of one walk, never printed

        /// What the parser builds for a glyph
        struct GlyphCost {
            uint64_t vertices = 0;
            uint64_t work = 0;
            float boundX = 0.0f;  // no coordinate is further from the origin
            float boundY = 0.0f;
            uint32_t depth = 0;
            GlyphState state = GlyphState::Unseen;
        };

        class OutlineCheck {
        public:
            OutlineCheck(const FontBytes& bytes, FontTable loca, FontTable glyf, uint32_t glyphCount, bool longOffsets, Vector<FontPatch>& patches)
                : _bytes(bytes), _loca(loca), _glyf(glyf), _glyphCount(glyphCount), _longOffsets(longOffsets), _patches(patches) {}

            std::expected<void, StringView> Run() {
                if (auto offsets = CheckOffsets(); !offsets) {
                    return offsets;
                }
                _costs.resize(_glyphCount);
                for (uint32_t glyph = 0; glyph < _glyphCount; ++glyph) {
                    if (auto checked = Visit(glyph, 0); !checked) {
                        return checked;
                    }
                }
                return {};
            }

        private:
            [[nodiscard]] size_t Offset(uint32_t index) const {
                return _longOffsets ? size_t{_bytes.U32(_loca.offset + size_t{4} * index)} : size_t{2} * _bytes.U16(_loca.offset + size_t{2} * index);
            }

            [[nodiscard]] std::expected<void, StringView> CheckOffsets() const {
                const size_t entrySize = _longOffsets ? sizeof(uint32_t) : sizeof(uint16_t);
                if ((size_t{_glyphCount} + 1) * entrySize > _loca.length) {
                    return Refuse("the 'loca' table is shorter than the number of glyphs");
                }
                size_t previous = 0;
                for (uint32_t i = 0; i <= _glyphCount; ++i) {
                    const size_t offset = Offset(i);
                    if (offset < previous || offset > _glyf.length) {
                        return Refuse("the 'loca' table goes back or past 'glyf'");
                    }
                    previous = offset;
                }
                return {};
            }

            std::expected<void, StringView> Visit(uint32_t glyph, uint32_t level) {
                GlyphCost& cost = _costs[glyph];
                if (cost.state == GlyphState::Done) {
                    return {};
                }
                if (cost.state == GlyphState::Open) {
                    return Refuse("a composite glyph contains itself");
                }
                if (level > kMaxCompositeDepth) {
                    return Refuse("the composite glyphs are nested too deeply");
                }
                cost.state = GlyphState::Open;
                const size_t start = _glyf.offset + Offset(glyph);
                const size_t end = _glyf.offset + Offset(glyph + 1);
                if (end > start) {
                    if (end - start < kGlyphHeaderSize) {
                        return Refuse("a glyph is shorter than its header");
                    }
                    const int16_t contourCount = _bytes.S16(start);
                    std::expected<void, StringView> checked;
                    if (contourCount > 0) {
                        checked = CheckSimple(cost, start, end, static_cast<uint32_t>(contourCount));
                    } else if (contourCount < 0) {
                        checked = CheckComposite(cost, start, end, level);
                    }
                    if (!checked) {
                        return checked;
                    }
                }
                cost.state = GlyphState::Done;
                return {};
            }

            std::expected<void, StringView> CheckSimple(GlyphCost& cost, size_t start, size_t end, uint32_t contourCount) {
                const size_t contourEnds = start + kGlyphHeaderSize;
                size_t at = contourEnds + size_t{2} * contourCount;
                // The instruction length follows the contour ends
                if (at + 2 > end) {
                    return Refuse("the contours of a glyph do not fit in it");
                }
                uint32_t pointCount = 0;
                for (uint32_t i = 0; i < contourCount; ++i) {
                    const uint32_t last = _bytes.U16(contourEnds + size_t{2} * i);
                    if (last < pointCount) {
                        return Refuse("the contours of a glyph do not follow each other");
                    }
                    pointCount = last + 1;
                }
                at += size_t{2} + _bytes.U16(at);
                if (at > end) {
                    return Refuse("the instructions of a glyph do not fit in it");
                }

                _flags.resize(pointCount);
                uint8_t flags = 0;
                size_t flagsAt = 0;
                uint32_t repeats = 0;
                size_t xSize = 0;
                size_t ySize = 0;
                uint32_t contour = 0;
                uint32_t contourStart = 0;
                for (uint32_t point = 0; point < pointCount; ++point) {
                    const bool repeated = repeats != 0;
                    if (!repeated) {
                        if (at >= end) {
                            return Refuse("the flags of a glyph do not fit in it");
                        }
                        flagsAt = at;
                        flags = _bytes.U8(at++);
                        if ((flags & kRepeat) != 0) {
                            if (at >= end) {
                                return Refuse("the flags of a glyph do not fit in it");
                            }
                            repeats = _bytes.U8(at++);
                        }
                    } else {
                        --repeats;
                    }
                    _flags[point] = flags;
                    xSize += (flags & kShortX) != 0 ? 1 : (flags & kSameX) != 0 ? 0 : 2;
                    ySize += (flags & kShortY) != 0 ? 1 : (flags & kSameY) != 0 ? 0 : 2;
                    if (point == _bytes.U16(contourEnds + size_t{2} * contour)) {
                        // The parser starts a contour that is off the curve with the point after it, which the last point of a glyph does not have.
                        // Shipped system fonts end a glyph so; one point has no ink, so it is put on the curve. An earlier such contour is read inside the glyph
                        if (point == contourStart && point + 1 == pointCount && (flags & kOnCurve) == 0) {
                            if (repeated) {
                                return Refuse("the last contour of a glyph is one point off the curve");
                            }
                            _patches.push_back({flagsAt, static_cast<uint8_t>(flags | kOnCurve)});
                        }
                        contourStart = point + 1;
                        ++contour;
                    }
                }
                if (xSize + ySize > end - at) {
                    return Refuse("the coordinates of a glyph do not fit in it");
                }

                cost.boundX = Bound(at, kShortX, kSameX);
                cost.boundY = Bound(at + xSize, kShortY, kSameY);
                // The parser's own bound of what it builds
                cost.vertices = uint64_t{pointCount} + uint64_t{2} * contourCount;
                cost.work = cost.vertices;
                return {};
            }

            /// How far from the origin the points of one axis go, whose deltas start at @p at; the flags are those of the last glyph
            [[nodiscard]] float Bound(size_t at, uint8_t shortBit, uint8_t sameBit) const {
                int32_t value = 0;
                float bound = 0.0f;
                for (const uint8_t flags : _flags) {
                    if ((flags & shortBit) != 0) {
                        const int32_t delta = _bytes.U8(at++);
                        value += (flags & sameBit) != 0 ? delta : -delta;
                    } else if ((flags & sameBit) == 0) {
                        value += _bytes.S16(at);
                        at += 2;
                    }
                    value = static_cast<int16_t>(value);
                    bound = std::max(bound, std::abs(static_cast<float>(value)));
                }
                return bound;
            }

            std::expected<void, StringView> CheckComposite(GlyphCost& cost, size_t start, size_t end, uint32_t level) {
                size_t at = start + kGlyphHeaderSize;
                uint16_t flags = 0;
                do {
                    if (at + 4 > end) {
                        return Refuse("a composite glyph is cut");
                    }
                    flags = _bytes.U16(at);
                    const uint32_t child = _bytes.U16(at + 2);
                    at += 4;

                    // As the parser reads: the arguments of point matching are not consumed, which its next fields follow
                    const bool hasOffsets = (flags & kArgumentsAreOffsets) != 0;
                    const bool words = (flags & kArgumentsAreWords) != 0;
                    const size_t argumentSize = !hasOffsets ? 0 : words ? 4 : 2;
                    const size_t scaleSize = (flags & kOneScale) != 0 ? 2 : (flags & kTwoScales) != 0 ? 4 : (flags & kMatrix) != 0 ? 8 : 0;
                    if (argumentSize + scaleSize > end - at) {
                        return Refuse("a composite glyph is cut");
                    }
                    float dx = 0.0f;
                    float dy = 0.0f;
                    if (hasOffsets) {
                        dx = words ? _bytes.S16(at) : static_cast<int8_t>(_bytes.U8(at));
                        dy = words ? _bytes.S16(at + 2) : static_cast<int8_t>(_bytes.U8(at + 1));
                        at += argumentSize;
                    }
                    float a = 1.0f;
                    float b = 0.0f;
                    float c = 0.0f;
                    float d = 1.0f;
                    const auto fixed = [this](size_t offset) { return static_cast<float>(_bytes.S16(offset)) / kFixedOne; };
                    if ((flags & kOneScale) != 0) {
                        a = d = fixed(at);
                    } else if ((flags & kTwoScales) != 0) {
                        a = fixed(at);
                        d = fixed(at + 2);
                    } else if ((flags & kMatrix) != 0) {
                        a = fixed(at);
                        b = fixed(at + 2);
                        c = fixed(at + 4);
                        d = fixed(at + 6);
                    }
                    at += scaleSize;

                    if (child >= _glyphCount) {
                        return Refuse("a composite glyph names a glyph the font does not have");
                    }
                    if (auto checked = Visit(child, level + 1); !checked) {
                        return checked;
                    }
                    const GlyphCost& part = _costs[child];
                    cost.vertices += part.vertices;
                    cost.work += 1 + part.work + cost.vertices;
                    cost.depth = std::max(cost.depth, part.depth + 1);
                    if (cost.depth > kMaxCompositeDepth) {
                        return Refuse("the composite glyphs are nested too deeply");
                    }
                    if (cost.work > kMaxCompositeWork) {
                        return Refuse("a composite glyph is too large");
                    }
                    // The parser multiplies each axis by the length of its column of the matrix once more
                    const float x = std::sqrt(a * a + b * b) * (std::abs(a) * part.boundX + std::abs(c) * part.boundY + std::abs(dx));
                    const float y = std::sqrt(c * c + d * d) * (std::abs(b) * part.boundX + std::abs(d) * part.boundY + std::abs(dy));
                    if (x > kMaxCoordinate || y > kMaxCoordinate) {
                        return Refuse("a composite glyph leaves the range of the coordinates");
                    }
                    cost.boundX = std::max(cost.boundX, x);
                    cost.boundY = std::max(cost.boundY, y);
                } while ((flags & kMoreComponents) != 0);
                return {};
            }

            const FontBytes& _bytes;
            FontTable _loca;
            FontTable _glyf;
            uint32_t _glyphCount;
            bool _longOffsets;
            Vector<FontPatch>& _patches;
            Vector<GlyphCost> _costs;
            Vector<uint8_t> _flags;  // of the points of the simple glyph at hand
        };

    }  // namespace

    std::expected<void, StringView> CheckTrueTypeOutlines(const FontBytes& bytes, FontTable loca, FontTable glyf, uint32_t glyphCount, bool longOffsets, Vector<FontPatch>& patches) {
        return OutlineCheck(bytes, loca, glyf, glyphCount, longOffsets, patches).Run();
    }

}  // namespace BECore::FontCheckDetail
