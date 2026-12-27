#include <BECore/Text/FontCheckInternal.h>
#include <cmath>

namespace BECore::FontCheckDetail {

    namespace {

        // The operators of a dictionary that the parser asks for; 0x100 marks a two byte one
        constexpr int kCharstringsKey = 17;
        constexpr int kPrivateKey = 18;
        constexpr int kSubrsKey = 19;
        constexpr int kCharstringTypeKey = 0x100 | 6;
        constexpr int kFdArrayKey = 0x100 | 36;
        constexpr int kFdSelectKey = 0x100 | 37;
        constexpr uint8_t kEscape = 12;
        constexpr uint8_t kFirstOperand = 28;
        constexpr uint8_t kRealOperand = 30;

        // The parser looks a dictionary up byte by byte, a font dictionary again for every glyph it draws
        constexpr size_t kMaxDictSize = 1 << 16;
        // FDSelect holds a byte for each glyph
        constexpr size_t kMaxFontDicts = 256;

        // The limits of the parser's interpreter
        constexpr size_t kMaxOperands = 48;
        constexpr size_t kMaxSubrDepth = 10;

        // What one glyph and the whole font may make the interpreter do, subroutines expanded
        constexpr uint32_t kMaxGlyphInstructions = 1 << 16;
        constexpr uint32_t kMaxGlyphVertices = 1 << 14;
        constexpr uint64_t kMaxFontInstructions = 1 << 26;
        constexpr uint64_t kMaxFontVertices = 1 << 24;
        // The parser keeps a point in 16 bits and casts it from float
        constexpr float kMaxCoordinate = 32767.0f;

        /// The parser's reader of a part of the table (stbtt__buf): past the end it reads zeros and stays there
        class CffBuffer {
        public:
            explicit CffBuffer(const FontBytes& bytes) : _bytes(bytes) {}

            [[nodiscard]] bool AtEnd() const {
                return _cursor >= _bytes.Size();
            }
            [[nodiscard]] size_t Cursor() const {
                return _cursor;
            }
            [[nodiscard]] uint8_t Peek8() const {
                return AtEnd() ? 0 : _bytes.U8(_cursor);
            }
            uint8_t Get8() {
                return AtEnd() ? 0 : _bytes.U8(_cursor++);
            }
            /// A position before the start or past the end is the end
            void Skip(int64_t count) {
                const int64_t target = static_cast<int64_t>(_cursor) + count;
                _cursor = target < 0 || target > static_cast<int64_t>(_bytes.Size()) ? _bytes.Size() : static_cast<size_t>(target);
            }
            uint32_t Get(uint32_t byteCount) {
                uint32_t value = 0;
                for (uint32_t i = 0; i < byteCount; ++i) {
                    value = (value << 8) | Get8();
                }
                return value;
            }
            /// An integer operand of a dictionary or a charstring; a negative one wraps
            uint32_t Int() {
                const uint32_t first = Get8();
                if (first >= 32 && first <= 246) {
                    return first - 139;
                }
                if (first >= 247 && first <= 250) {
                    return (first - 247) * 256 + Get8() + 108;
                }
                if (first >= 251 && first <= 254) {
                    return 0u - (first - 251) * 256 - Get8() - 108;
                }
                if (first == 28) {
                    return Get(2);
                }
                return first == 29 ? Get(4) : 0;
            }

        private:
            FontBytes _bytes;
            size_t _cursor = 0;
        };

        /// The operands of @p key, the first time the dictionary has it; @p out keeps what the dictionary does not give
        void ReadDictInts(const FontBytes& dict, int key, Span<uint32_t> out) {
            CffBuffer buffer(dict);
            while (!buffer.AtEnd()) {
                const size_t start = buffer.Cursor();
                while (buffer.Peek8() >= kFirstOperand) {
                    if (buffer.Peek8() != kRealOperand) {
                        buffer.Int();
                        continue;
                    }
                    // A real number is nibbles up to 0xF
                    buffer.Skip(1);
                    while (!buffer.AtEnd()) {
                        const uint8_t pair = buffer.Get8();
                        if ((pair & 0x0F) == 0x0F || (pair >> 4) == 0x0F) {
                            break;
                        }
                    }
                }
                const size_t end = buffer.Cursor();
                int op = buffer.Get8();
                if (op == kEscape) {
                    op = buffer.Get8() | 0x100;
                }
                if (op == key) {
                    CffBuffer operands(dict.Slice(start, end - start));
                    for (size_t i = 0; i < out.size() && !operands.AtEnd(); ++i) {
                        out[i] = operands.Int();
                    }
                    return;
                }
            }
        }

        [[nodiscard]] uint32_t ReadDictInt(const FontBytes& dict, int key, uint32_t otherwise) {
            uint32_t value = otherwise;
            ReadDictInts(dict, key, Span<uint32_t>(&value, 1));
            return value;
        }

        /// An INDEX of the table whose offsets are known to stay inside it
        struct CffIndex {
            uint32_t count = 0;
            uint8_t offsetSize = 0;
            size_t offsets = 0;  // where they are
            size_t base = 0;     // what they count from
            size_t end = 0;      // what follows the INDEX

            [[nodiscard]] uint32_t Offset(const FontBytes& table, size_t i) const {
                uint32_t value = 0;
                for (size_t k = 0; k < offsetSize; ++k) {
                    value = (value << 8) | table.U8(offsets + i * offsetSize + k);
                }
                return value;
            }
            [[nodiscard]] FontTable Element(const FontBytes& table, size_t i) const {
                const uint32_t start = Offset(table, i);
                return {base + start, Offset(table, i + 1) - start};
            }
        };

        [[nodiscard]] Optional<CffIndex> ReadIndex(const FontBytes& table, size_t at) {
            if (!table.Fits(at, 2)) {
                return std::nullopt;
            }
            CffIndex index;
            index.count = table.U16(at);
            if (index.count == 0) {
                index.end = at + 2;
                return index;
            }
            if (!table.Fits(at + 2, 1)) {
                return std::nullopt;
            }
            index.offsetSize = table.U8(at + 2);
            index.offsets = at + 3;
            const size_t offsetBytes = (size_t{index.count} + 1) * index.offsetSize;
            if (index.offsetSize < 1 || index.offsetSize > 4 || !table.Fits(index.offsets, offsetBytes)) {
                return std::nullopt;
            }
            // An offset of 1 is the first byte after the offsets
            index.base = index.offsets + offsetBytes - 1;
            uint32_t previous = 1;
            for (size_t i = 0; i <= index.count; ++i) {
                const uint32_t offset = index.Offset(table, i);
                if (offset < previous) {
                    return std::nullopt;
                }
                previous = offset;
            }
            if (!table.Fits(index.base, previous)) {
                return std::nullopt;
            }
            index.end = index.base + previous;
            return index;
        }

        /// The local subroutines that the private dictionary of a Top or a Font DICT names, none when it names none
        [[nodiscard]] std::expected<CffIndex, StringView> ReadSubrs(const FontBytes& table, const FontBytes& dict) {
            uint32_t location[2] = {0, 0};  // the size and the offset of the private dictionary
            ReadDictInts(dict, kPrivateKey, Span<uint32_t>(location, 2));
            if (location[0] == 0 || location[1] == 0) {
                return CffIndex{};
            }
            if (location[0] > kMaxDictSize || !table.Fits(location[1], location[0])) {
                return Refuse("a private dictionary of the 'CFF' table does not fit in it");
            }
            const uint32_t subrs = ReadDictInt(table.Slice(location[1], location[0]), kSubrsKey, 0);
            if (subrs == 0) {
                return CffIndex{};
            }
            const Optional<CffIndex> index = ReadIndex(table, size_t{location[1]} + subrs);
            if (!index) {
                return Refuse("the local subroutines of the 'CFF' table do not fit in it");
            }
            return *index;
        }

        /// Runs the charstrings as the parser's interpreter would, without building anything
        class CharstringCheck {
        public:
            CharstringCheck(const FontBytes& table, const CffIndex& globalSubrs) : _table(table), _globalSubrs(globalSubrs) {}

            /**
             * Runs one glyph whose local subroutines are @p subrs. Where the parser would stop at an error the glyph is just empty, so that is no refusal.
             */
            [[nodiscard]] std::expected<void, StringView> Run(FontTable code, const CffIndex& subrs) {
                _sp = 0;
                _depth = 0;
                _maskBits = 0;
                _inHeader = true;
                _instructions = 0;
                _vertices = 0;
                _x = _y = _firstX = _firstY = 0.0f;
                _inRange = true;
                _code = CffBuffer(_table.Slice(code.offset, code.length));

                bool running = true;
                while (running && !_code.AtEnd()) {
                    ++_instructions;
                    running = Step(subrs);
                    if (_instructions > kMaxGlyphInstructions || _vertices > kMaxGlyphVertices) {
                        return Refuse("a glyph of the 'CFF' table takes too long to draw");
                    }
                    if (!_inRange) {
                        return Refuse("a glyph of the 'CFF' table leaves the range of the coordinates");
                    }
                }
                _fontInstructions += _instructions;
                _fontVertices += _vertices;
                if (_fontInstructions > kMaxFontInstructions || _fontVertices > kMaxFontVertices) {
                    return Refuse("the glyphs of the 'CFF' table take too long to draw");
                }
                return {};
            }

        private:
            /// One byte of the charstring with what follows it; false where the parser returns
            [[nodiscard]] bool Step(const CffIndex& subrs) {
                const uint8_t op = _code.Get8();
                switch (op) {
                    case 0x13:  // hintmask
                    case 0x14:  // cntrmask
                        if (_inHeader) {
                            _maskBits += _sp / 2;
                        }
                        _inHeader = false;
                        _code.Skip(static_cast<int64_t>((_maskBits + 7) / 8));
                        break;
                    case 0x01:  // hstem
                    case 0x03:  // vstem
                    case 0x12:  // hstemhm
                    case 0x17:  // vstemhm
                        _maskBits += _sp / 2;
                        break;
                    case 0x15:  // rmoveto
                        _inHeader = false;
                        if (_sp < 2) {
                            return false;
                        }
                        MoveTo(_stack[_sp - 2], _stack[_sp - 1]);
                        break;
                    case 0x04:  // vmoveto
                    case 0x16:  // hmoveto
                        _inHeader = false;
                        if (_sp < 1) {
                            return false;
                        }
                        MoveTo(op == 0x16 ? _stack[_sp - 1] : 0.0f, op == 0x04 ? _stack[_sp - 1] : 0.0f);
                        break;
                    case 0x05:  // rlineto
                        if (_sp < 2) {
                            return false;
                        }
                        for (size_t i = 0; i + 1 < _sp; i += 2) {
                            LineTo(_stack[i], _stack[i + 1]);
                        }
                        break;
                    case 0x06:  // hlineto
                    case 0x07:  // vlineto
                        if (_sp < 1) {
                            return false;
                        }
                        AlternatingLines(op == 0x06);
                        break;
                    case 0x1E:  // vhcurveto
                    case 0x1F:  // hvcurveto
                        if (_sp < 4) {
                            return false;
                        }
                        AlternatingCurves(op == 0x1F);
                        break;
                    case 0x08:  // rrcurveto
                        if (_sp < 6) {
                            return false;
                        }
                        for (size_t i = 0; i + 5 < _sp; i += 6) {
                            CurveAt(i);
                        }
                        break;
                    case 0x18: {  // rcurveline
                        if (_sp < 8) {
                            return false;
                        }
                        size_t i = 0;
                        for (; i + 5 < _sp - 2; i += 6) {
                            CurveAt(i);
                        }
                        if (i + 1 >= _sp) {
                            return false;
                        }
                        LineTo(_stack[i], _stack[i + 1]);
                        break;
                    }
                    case 0x19: {  // rlinecurve
                        if (_sp < 8) {
                            return false;
                        }
                        size_t i = 0;
                        for (; i + 1 < _sp - 6; i += 2) {
                            LineTo(_stack[i], _stack[i + 1]);
                        }
                        if (i + 5 >= _sp) {
                            return false;
                        }
                        CurveAt(i);
                        break;
                    }
                    case 0x1A:  // vvcurveto
                    case 0x1B:  // hhcurveto
                        if (_sp < 4) {
                            return false;
                        }
                        ParallelCurves(op == 0x1B);
                        break;
                    case 0x0A:  // callsubr
                    case 0x1D:  // callgsubr
                        return Call(op == 0x0A ? subrs : _globalSubrs);
                    case 0x0B:  // return
                        if (_depth == 0) {
                            return false;
                        }
                        _code = *_callers[--_depth];
                        return true;
                    case 0x0E:  // endchar
                        CloseShape();
                        return false;
                    case kEscape:
                        if (!Flex(_code.Get8())) {
                            return false;
                        }
                        break;
                    default:
                        return Push(op);
                }
                _sp = 0;
                return true;
            }

            [[nodiscard]] bool Push(uint8_t op) {
                if (op != 255 && op != kFirstOperand && op < 32) {
                    return false;
                }
                float value = 0.0f;
                if (op == 255) {
                    value = static_cast<float>(static_cast<int32_t>(_code.Get(4))) / 0x10000;
                } else {
                    _code.Skip(-1);
                    value = static_cast<float>(static_cast<int16_t>(_code.Int()));
                }
                if (_sp >= kMaxOperands) {
                    return false;
                }
                _stack[_sp++] = value;
                return true;
            }

            /// The operands stay for the subroutine
            [[nodiscard]] bool Call(const CffIndex& subrs) {
                if (_sp < 1) {
                    return false;
                }
                const int32_t number = static_cast<int32_t>(_stack[--_sp]);
                if (_depth >= kMaxSubrDepth) {
                    return false;
                }
                const int32_t count = static_cast<int32_t>(subrs.count);
                const int32_t bias = count >= 33900 ? 32768 : count >= 1240 ? 1131 : 107;
                const int32_t index = number + bias;
                if (index < 0 || index >= count) {
                    return false;
                }
                const FontTable called = subrs.Element(_table, static_cast<size_t>(index));
                if (called.length == 0) {
                    return false;
                }
                _callers[_depth++] = _code;
                _code = CffBuffer(_table.Slice(called.offset, called.length));
                return true;
            }

            void Track(float x, float y) {
                _inRange = _inRange && std::abs(x) <= kMaxCoordinate && std::abs(y) <= kMaxCoordinate;
            }

            void CloseShape() {
                if (_firstX != _x || _firstY != _y) {
                    ++_vertices;
                }
            }

            void MoveTo(float dx, float dy) {
                CloseShape();
                _firstX = _x = _x + dx;
                _firstY = _y = _y + dy;
                Track(_x, _y);
                ++_vertices;
            }

            void LineTo(float dx, float dy) {
                _x += dx;
                _y += dy;
                Track(_x, _y);
                ++_vertices;
            }

            void CurveTo(float dx1, float dy1, float dx2, float dy2, float dx3, float dy3) {
                const float x1 = _x + dx1;
                const float y1 = _y + dy1;
                const float x2 = x1 + dx2;
                const float y2 = y1 + dy2;
                _x = x2 + dx3;
                _y = y2 + dy3;
                Track(x1, y1);
                Track(x2, y2);
                Track(_x, _y);
                ++_vertices;
            }

            /// A curve of the six operands at @p i
            void CurveAt(size_t i) {
                CurveTo(_stack[i], _stack[i + 1], _stack[i + 2], _stack[i + 3], _stack[i + 4], _stack[i + 5]);
            }

            void AlternatingLines(bool horizontal) {
                for (size_t i = 0; i < _sp; ++i, horizontal = !horizontal) {
                    LineTo(horizontal ? _stack[i] : 0.0f, horizontal ? 0.0f : _stack[i]);
                }
            }

            void AlternatingCurves(bool horizontal) {
                for (size_t i = 0; i + 3 < _sp; i += 4, horizontal = !horizontal) {
                    const float last = _sp - i == 5 ? _stack[i + 4] : 0.0f;
                    if (horizontal) {
                        CurveTo(_stack[i], 0.0f, _stack[i + 1], _stack[i + 2], last, _stack[i + 3]);
                    } else {
                        CurveTo(0.0f, _stack[i], _stack[i + 1], _stack[i + 2], _stack[i + 3], last);
                    }
                }
            }

            void ParallelCurves(bool horizontal) {
                size_t i = 0;
                float first = 0.0f;
                if ((_sp & 1) != 0) {
                    first = _stack[i++];
                }
                for (; i + 3 < _sp; i += 4) {
                    if (horizontal) {
                        CurveTo(_stack[i], first, _stack[i + 1], _stack[i + 2], _stack[i + 3], 0.0f);
                    } else {
                        CurveTo(first, _stack[i], _stack[i + 1], _stack[i + 2], 0.0f, _stack[i + 3]);
                    }
                    first = 0.0f;
                }
            }

            [[nodiscard]] bool Flex(uint8_t op) {
                const auto& s = _stack;
                switch (op) {
                    case 0x22:  // hflex
                        if (_sp < 7) {
                            return false;
                        }
                        CurveTo(s[0], 0.0f, s[1], s[2], s[3], 0.0f);
                        CurveTo(s[4], 0.0f, s[5], -s[2], s[6], 0.0f);
                        return true;
                    case 0x23:  // flex
                        if (_sp < 13) {
                            return false;
                        }
                        CurveAt(0);
                        CurveAt(6);
                        return true;
                    case 0x24:  // hflex1
                        if (_sp < 9) {
                            return false;
                        }
                        CurveTo(s[0], s[1], s[2], s[3], s[4], 0.0f);
                        CurveTo(s[5], 0.0f, s[6], s[7], s[8], -(s[1] + s[3] + s[7]));
                        return true;
                    case 0x25: {  // flex1
                        if (_sp < 11) {
                            return false;
                        }
                        const float dx = s[0] + s[2] + s[4] + s[6] + s[8];
                        const float dy = s[1] + s[3] + s[5] + s[7] + s[9];
                        const bool wide = std::abs(dx) > std::abs(dy);
                        CurveAt(0);
                        CurveTo(s[6], s[7], s[8], s[9], wide ? s[10] : -dx, wide ? -dy : s[10]);
                        return true;
                    }
                    default:
                        return false;
                }
            }

            FontBytes _table;
            const CffIndex& _globalSubrs;
            CffBuffer _code{FontBytes({})};
            Optional<CffBuffer> _callers[kMaxSubrDepth];
            float _stack[kMaxOperands] = {};
            size_t _sp = 0;
            size_t _depth = 0;
            size_t _maskBits = 0;
            bool _inHeader = true;
            bool _inRange = true;
            uint32_t _instructions = 0;
            uint32_t _vertices = 0;
            uint64_t _fontInstructions = 0;
            uint64_t _fontVertices = 0;
            float _x = 0.0f;
            float _y = 0.0f;
            float _firstX = 0.0f;
            float _firstY = 0.0f;
        };

        /// The font dictionary of each glyph of a CID font, as FDSelect at @p at names them
        [[nodiscard]] std::expected<void, StringView> ReadFontDictSelect(const FontBytes& table, size_t at, Span<uint8_t> selected) {
            constexpr const char* kCut = "the FDSelect of the 'CFF' table does not fit in it";
            if (!table.Fits(at, 1)) {
                return Refuse(kCut);
            }
            const uint8_t format = table.U8(at);
            if (format == 0) {
                if (!table.Fits(at + 1, selected.size())) {
                    return Refuse(kCut);
                }
                for (size_t glyph = 0; glyph < selected.size(); ++glyph) {
                    selected[glyph] = table.U8(at + 1 + glyph);
                }
                return {};
            }
            if (format != 3 || !table.Fits(at + 1, 4)) {
                return Refuse(kCut);
            }
            const size_t rangeCount = table.U16(at + 1);
            size_t first = table.U16(at + 3);
            if (first != 0 || !table.Fits(at + 5, 3 * rangeCount)) {
                return Refuse(kCut);
            }
            for (size_t i = 0; i < rangeCount; ++i) {
                const uint8_t dict = table.U8(at + 5 + 3 * i);
                const size_t next = table.U16(at + 6 + 3 * i);
                if (next < first) {
                    return Refuse("the ranges of the FDSelect of the 'CFF' table go back");
                }
                for (size_t glyph = first; glyph < std::min(next, selected.size()); ++glyph) {
                    selected[glyph] = dict;
                }
                first = next;
            }
            if (first < selected.size()) {
                return Refuse("the FDSelect of the 'CFF' table leaves glyphs out");
            }
            return {};
        }

    }  // namespace

    std::expected<void, StringView> CheckCffOutlines(const FontBytes& table, uint32_t glyphCount) {
        constexpr const char* kCut = "an INDEX of the 'CFF' table does not fit in it";
        if (!table.Fits(0, 3)) {
            return Refuse("the header of the 'CFF' table is cut");
        }
        // The name, Top DICT, string and global subroutine INDEXes follow the header, whose size is its third byte
        const auto names = ReadIndex(table, table.U8(2));
        const auto topDicts = names ? ReadIndex(table, names->end) : std::nullopt;
        const auto strings = topDicts ? ReadIndex(table, topDicts->end) : std::nullopt;
        const auto globalSubrs = strings ? ReadIndex(table, strings->end) : std::nullopt;
        if (!globalSubrs || topDicts->count == 0) {
            return Refuse(kCut);
        }

        const FontTable topRange = topDicts->Element(table, 0);
        if (topRange.length > kMaxDictSize) {
            return Refuse("the Top DICT of the 'CFF' table is too large");
        }
        const FontBytes top = table.Slice(topRange.offset, topRange.length);
        if (ReadDictInt(top, kCharstringTypeKey, 2) != 2) {
            return Refuse("the charstrings of the 'CFF' table are not of type 2");
        }
        const uint32_t charstringsAt = ReadDictInt(top, kCharstringsKey, 0);
        const auto charstrings = charstringsAt != 0 ? ReadIndex(table, charstringsAt) : std::nullopt;
        if (!charstrings || charstrings->count < glyphCount) {
            return Refuse("the 'CFF' table does not hold a charstring for every glyph");
        }
        const auto localSubrs = ReadSubrs(table, top);
        if (!localSubrs) {
            return std::unexpected(localSubrs.error());
        }

        // A CID font takes the subroutines of a glyph from the font dictionary that FDSelect names
        Vector<CffIndex> dictSubrs;
        Vector<uint8_t> glyphDicts;
        if (const uint32_t fontDictsAt = ReadDictInt(top, kFdArrayKey, 0); fontDictsAt != 0) {
            const uint32_t selectAt = ReadDictInt(top, kFdSelectKey, 0);
            const auto fontDicts = ReadIndex(table, fontDictsAt);
            if (selectAt == 0 || !fontDicts) {
                return Refuse("the font dictionaries of the 'CFF' table do not fit in it");
            }
            const size_t dictCount = std::min<size_t>(fontDicts->count, kMaxFontDicts);
            for (size_t i = 0; i < dictCount; ++i) {
                const FontTable range = fontDicts->Element(table, i);
                if (range.length > kMaxDictSize) {
                    return Refuse("a font dictionary of the 'CFF' table is too large");
                }
                const auto subrs = ReadSubrs(table, table.Slice(range.offset, range.length));
                if (!subrs) {
                    return std::unexpected(subrs.error());
                }
                dictSubrs.push_back(*subrs);
            }
            glyphDicts.resize(glyphCount);
            if (auto selected = ReadFontDictSelect(table, selectAt, Span<uint8_t>(glyphDicts.data(), glyphDicts.size())); !selected) {
                return selected;
            }
        }

        CharstringCheck check(table, *globalSubrs);
        for (uint32_t glyph = 0; glyph < glyphCount; ++glyph) {
            const CffIndex* subrs = &*localSubrs;
            if (!glyphDicts.empty()) {
                if (glyphDicts[glyph] >= dictSubrs.size()) {
                    return Refuse("the FDSelect of the 'CFF' table names a font dictionary it does not have");
                }
                subrs = &dictSubrs[glyphDicts[glyph]];
            }
            if (auto run = check.Run(charstrings->Element(table, glyph), *subrs); !run) {
                return run;
            }
        }
        return {};
    }

}  // namespace BECore::FontCheckDetail
