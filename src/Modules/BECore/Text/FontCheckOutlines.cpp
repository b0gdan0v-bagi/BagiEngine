#include <BECore/Text/FontCheck.h>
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
        // A repeated flag makes many points of two bytes, so the size of the file does not bound what this check walks
        constexpr uint64_t kMaxFontPoints = 1 << 25;
        // The parser keeps a coordinate in 16 bits and casts a transformed one from float
        constexpr float kMaxCoordinate = 32767.0f;

        CORE_ENUM(GlyphState, uint8_t, Unseen, Open, Done)

        /// What the parser builds for a glyph
        struct GlyphCost {
            uint64_t vertices = 0;
            uint64_t work = 0;
            float boundX = 0.0f;  // no coordinate is further from the origin
            float boundY = 0.0f;
            float sizeX = 0.0f;  // no part of it is wider
            float sizeY = 0.0f;
            uint32_t depth = 0;
            GlyphState state = GlyphState::Unseen;
        };

        /// How the points of one axis of a simple glyph lie
        struct AxisExtent {
            float bound = 0.0f;  // the furthest from the origin
            float size = 0.0f;   // between the two furthest apart
        };

        class OutlineCheck {
        public:
            OutlineCheck(const FontBytes& bytes, FontTable loca, FontTable glyf, uint32_t glyphCount, uint32_t unitsPerEm, bool longOffsets, Vector<FontPatch>& patches)
                : _bytes(bytes), _loca(loca), _glyf(glyf), _glyphCount(glyphCount), _longOffsets(longOffsets), _patches(patches), _maxSize(static_cast<float>(unitsPerEm * kMaxGlyphEms)) {}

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
                // The parser's own bound of what it builds
                cost.vertices = uint64_t{pointCount} + uint64_t{2} * contourCount;
                if (cost.vertices > kMaxGlyphVertices) {
                    return Refuse("a glyph has too many points");
                }
                _fontPoints += pointCount;
                if (_fontPoints > kMaxFontPoints) {
                    return Refuse("the glyphs have too many points together");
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

                const AxisExtent x = Extent(at, kShortX, kSameX);
                const AxisExtent y = Extent(at + xSize, kShortY, kSameY);
                cost.boundX = x.bound;
                cost.boundY = y.bound;
                cost.sizeX = x.size;
                cost.sizeY = y.size;
                if (cost.sizeX > _maxSize || cost.sizeY > _maxSize) {
                    return Refuse("a glyph is larger than a glyph can be");
                }
                cost.work = cost.vertices;
                return {};
            }

            /// The points of one axis, whose deltas start at @p at; the flags are those of the last glyph
            [[nodiscard]] AxisExtent Extent(size_t at, uint8_t shortBit, uint8_t sameBit) const {
                int32_t value = 0;
                float lowest = kMaxCoordinate;
                float highest = -kMaxCoordinate - 1.0f;
                for (const uint8_t flags : _flags) {
                    if ((flags & shortBit) != 0) {
                        const int32_t delta = _bytes.U8(at++);
                        value += (flags & sameBit) != 0 ? delta : -delta;
                    } else if ((flags & sameBit) == 0) {
                        value += _bytes.S16(at);
                        at += 2;
                    }
                    value = static_cast<int16_t>(value);
                    lowest = std::min(lowest, static_cast<float>(value));
                    highest = std::max(highest, static_cast<float>(value));
                }
                return {std::max(std::abs(lowest), std::abs(highest)), highest - lowest};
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
                    if (cost.vertices > kMaxGlyphVertices || cost.work > kMaxCompositeWork) {
                        return Refuse("a composite glyph is too large");
                    }
                    // The parser multiplies each axis by the length of its column of the matrix once more
                    const float columnX = std::sqrt(a * a + b * b);
                    const float columnY = std::sqrt(c * c + d * d);
                    const float x = columnX * (std::abs(a) * part.boundX + std::abs(c) * part.boundY + std::abs(dx));
                    const float y = columnY * (std::abs(b) * part.boundX + std::abs(d) * part.boundY + std::abs(dy));
                    if (x > kMaxCoordinate || y > kMaxCoordinate) {
                        return Refuse("a composite glyph leaves the range of the coordinates");
                    }
                    cost.boundX = std::max(cost.boundX, x);
                    cost.boundY = std::max(cost.boundY, y);
                    // Moving a part does not change how finely it is cut, scaling it does
                    cost.sizeX = std::max(cost.sizeX, columnX * (std::abs(a) * part.sizeX + std::abs(c) * part.sizeY));
                    cost.sizeY = std::max(cost.sizeY, columnY * (std::abs(b) * part.sizeX + std::abs(d) * part.sizeY));
                    if (cost.sizeX > _maxSize || cost.sizeY > _maxSize) {
                        return Refuse("a part of a composite glyph is larger than a glyph can be");
                    }
                } while ((flags & kMoreComponents) != 0);
                return {};
            }

            const FontBytes& _bytes;
            FontTable _loca;
            FontTable _glyf;
            uint32_t _glyphCount;
            bool _longOffsets;
            Vector<FontPatch>& _patches;
            // The parser cuts a curve into pieces by its size in pixels, whatever box the glyph claims
            float _maxSize;
            Vector<GlyphCost> _costs;
            Vector<uint8_t> _flags;    // of the points of the simple glyph at hand
            uint64_t _fontPoints = 0;  // of the simple glyphs checked so far
        };

    }  // namespace

    std::expected<void, StringView> CheckTrueTypeOutlines(const FontBytes& bytes, FontTable loca, FontTable glyf, uint32_t glyphCount, uint32_t unitsPerEm, bool longOffsets,
                                                          Vector<FontPatch>& patches) {
        return OutlineCheck(bytes, loca, glyf, glyphCount, unitsPerEm, longOffsets, patches).Run();
    }

}  // namespace BECore::FontCheckDetail
