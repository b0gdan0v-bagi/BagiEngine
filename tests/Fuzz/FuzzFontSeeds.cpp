#include "FuzzFontSeeds.h"

#include <Fuzz/FuzzSeeds.h>

namespace BECore::Fuzz {

    namespace {

        constexpr uint16_t kUnitsPerEm = 1000;
        constexpr int16_t kAscent = 800;
        constexpr int16_t kDescent = -200;
        constexpr uint16_t kAdvance = 600;
        constexpr size_t kHeadSize = 54;
        constexpr size_t kHheaSize = 36;
        constexpr size_t kMaxpSize = 32;
        constexpr uint32_t kVersion1 = 0x00010000;
        constexpr uint32_t kOpenTypeVersion = 0x4F54544F;  // 'OTTO'
        constexpr uint32_t kHeadMagic = 0x5F0F3CF5;
        constexpr uint16_t kMoreComponents = 0x0020;
        constexpr uint16_t kOffsetsInWords = 0x0003;
        constexpr uint16_t kOnCurve = 0x01;

        void Append16(FuzzBytes& bytes, uint16_t value) {
            bytes.push_back(static_cast<uint8_t>(value >> 8));
            bytes.push_back(static_cast<uint8_t>(value & 0xFF));
        }

        void Append32(FuzzBytes& bytes, uint32_t value) {
            Append16(bytes, static_cast<uint16_t>(value >> 16));
            Append16(bytes, static_cast<uint16_t>(value & 0xFFFF));
        }

        void AppendSigned(FuzzBytes& bytes, int value) {
            Append16(bytes, static_cast<uint16_t>(value));
        }

        /// The header of a glyph: the number of contours and a box that holds any glyph of the seed
        void AppendGlyphHeader(FuzzBytes& bytes, int contourCount) {
            AppendSigned(bytes, contourCount);
            AppendSigned(bytes, 0);
            AppendSigned(bytes, kDescent);
            AppendSigned(bytes, kAdvance);
            AppendSigned(bytes, kAscent);
        }

        /// A number of a dictionary in the form of five bytes, so that offsets may be written before they are known
        void AppendDictNumber(FuzzBytes& bytes, size_t value) {
            bytes.push_back(29);
            Append32(bytes, static_cast<uint32_t>(value));
        }

        /// An INDEX with offsets of two bytes
        FuzzBytes MakeIndex(const Vector<FuzzBytes>& elements) {
            FuzzBytes bytes;
            Append16(bytes, static_cast<uint16_t>(elements.size()));
            if (elements.empty()) {
                return bytes;
            }
            bytes.push_back(2);
            size_t offset = 1;
            Append16(bytes, static_cast<uint16_t>(offset));
            for (const FuzzBytes& element : elements) {
                offset += element.size();
                Append16(bytes, static_cast<uint16_t>(offset));
            }
            for (const FuzzBytes& element : elements) {
                bytes.insert(bytes.end(), element.begin(), element.end());
            }
            return bytes;
        }

        struct NamedTable {
            const char* tag;
            const FuzzBytes* bytes;
        };

        /// The tables of the font in the order their tags sort, as a font at @p base of a file
        FuzzBytes BuildAt(const FontSeed& seed, size_t base) {
            const NamedTable tables[] = {
                {"CFF ", &seed.cff},  {"GPOS", &seed.gpos}, {"cmap", &seed.cmap}, {"glyf", &seed.glyf}, {"head", &seed.head}, {"hhea", &seed.hhea},
                {"hmtx", &seed.hmtx}, {"kern", &seed.kern}, {"loca", &seed.loca}, {"maxp", &seed.maxp}, {"name", &seed.name},
            };
            uint16_t count = 0;
            for (const auto& [tag, table] : tables) {
                count += table->empty() ? 0 : 1;
            }

            FuzzBytes font;
            Append32(font, seed.cff.empty() ? kVersion1 : kOpenTypeVersion);
            Append16(font, count);
            Append16(font, 0);  // the search fields of the directory, which the parser does not read
            Append16(font, 0);
            Append16(font, 0);

            size_t offset = base + font.size() + size_t{16} * count;
            FuzzBytes bodies;
            for (const auto& [tag, table] : tables) {
                if (table->empty()) {
                    continue;
                }
                font.insert(font.end(), tag, tag + 4);
                Append32(font, 0);  // checksum
                Append32(font, static_cast<uint32_t>(offset + bodies.size()));
                Append32(font, static_cast<uint32_t>(table->size()));
                bodies.insert(bodies.end(), table->begin(), table->end());
                bodies.resize((bodies.size() + 3) & ~size_t{3}, uint8_t{0});
            }
            font.insert(font.end(), bodies.begin(), bodies.end());
            return font;
        }

    }  // namespace

    namespace {

        /// The head of a `GPOS` table of one pair lookup with one subtable, which follows
        FuzzBytes PositioningHead() {
            FuzzBytes bytes;
            for (const uint16_t field : {1, 0, 0, 0, 10}) {  // version 1.0, no scripts and features, the lookup list
                Append16(bytes, field);
            }
            for (const uint16_t field : {1, 4}) {  // one lookup
                Append16(bytes, field);
            }
            for (const uint16_t field : {2, 0, 1, 8}) {  // pair positioning, no flags, one subtable
                Append16(bytes, field);
            }
            return bytes;
        }

    }  // namespace

    void AppendCharstringNumber(FuzzBytes& code, int16_t value) {
        code.push_back(28);
        Append16(code, static_cast<uint16_t>(value));
    }

    FuzzBytes MakeCharstring(const Vector<int16_t>& numbers, uint8_t op) {
        FuzzBytes code;
        for (const int16_t number : numbers) {
            AppendCharstringNumber(code, number);
        }
        code.push_back(op);
        return code;
    }

    FuzzBytes MakeCffTable(const CffSeed& seed) {
        constexpr size_t kPrivateSize = 6;  // of a private dictionary that names its subroutines
        const bool cid = !seed.glyphDicts.empty();
        const FuzzBytes header = {1, 0, 4, 2};
        const FuzzBytes names = MakeIndex({FuzzBytes{'F'}});
        const FuzzBytes globalSubrs = MakeIndex(seed.globalSubrs);
        const FuzzBytes charstrings = MakeIndex(seed.charstrings);
        const FuzzBytes localSubrs = seed.localSubrs.empty() ? FuzzBytes() : MakeIndex(seed.localSubrs);
        const size_t privateSize = seed.localSubrs.empty() ? 0 : kPrivateSize;

        // The Top DICT: the charstrings, then the private dictionary, or for a CID font the FDArray and the FDSelect
        const size_t topSize = cid ? 6 + 7 + 7 : 6 + 11;
        const size_t topIndexSize = 7 + topSize;
        const size_t charstringsAt = header.size() + names.size() + topIndexSize + 2 + globalSubrs.size();
        const size_t privateAt = charstringsAt + charstrings.size();
        const size_t fontDictsAt = privateAt + privateSize + localSubrs.size();

        FuzzBytes privateDict;
        AppendDictNumber(privateDict, privateSize);
        AppendDictNumber(privateDict, privateAt);
        privateDict.push_back(18);
        const FuzzBytes fontDicts = cid ? MakeIndex({privateDict}) : FuzzBytes();

        FuzzBytes top;
        AppendDictNumber(top, charstringsAt);
        top.push_back(17);
        if (cid) {
            AppendDictNumber(top, fontDictsAt);
            top.insert(top.end(), {12, 36});
            AppendDictNumber(top, fontDictsAt + fontDicts.size());
            top.insert(top.end(), {12, 37});
        } else {
            top.insert(top.end(), privateDict.begin(), privateDict.end());
        }

        FuzzBytes table = header;
        const auto append = [&table](const FuzzBytes& bytes) { table.insert(table.end(), bytes.begin(), bytes.end()); };
        append(names);
        append(MakeIndex({top}));
        Append16(table, 0);  // no strings
        append(globalSubrs);
        append(charstrings);
        if (!seed.localSubrs.empty()) {
            AppendDictNumber(table, kPrivateSize);  // the subroutines follow the private dictionary
            table.push_back(19);
            append(localSubrs);
        }
        if (cid) {
            append(fontDicts);
            table.push_back(0);
            append(seed.glyphDicts);
        }
        return table;
    }

    CffSeed MakeCffGlyphs() {
        constexpr uint8_t kReturn = 11;
        constexpr uint8_t kEndChar = 14;
        constexpr uint8_t kMoveTo = 21;
        constexpr uint8_t kLineTo = 5;
        constexpr uint8_t kCallSubr = 10;
        constexpr uint8_t kCallGlobalSubr = 29;
        constexpr int16_t kFirstSubr = -107;  // the number of the first of a few subroutines

        const auto join = [](std::initializer_list<FuzzBytes> parts) {
            FuzzBytes code;
            for (const FuzzBytes& part : parts) {
                code.insert(code.end(), part.begin(), part.end());
            }
            return code;
        };
        const FuzzBytes end = {kEndChar};
        const FuzzBytes triangle = join({MakeCharstring({300, 700, 300, -700}, kLineTo), {kReturn}});

        CffSeed seed;
        seed.localSubrs = {triangle};
        seed.globalSubrs = {triangle};
        seed.charstrings = {
            join({MakeCharstring({50, 0}, kMoveTo), MakeCharstring({0, 700, 500, 0, 0, -700}, kLineTo), end}),
            join({MakeCharstring({0, 0}, kMoveTo), MakeCharstring({kFirstSubr}, kCallSubr), end}),
            end,
            join({MakeCharstring({0, 0}, kMoveTo), MakeCharstring({kFirstSubr}, kCallGlobalSubr), end}),
        };
        return seed;
    }

    void FontSeed::SetCffGlyphs(const CffSeed& glyphs) {
        SetGlyphs(Vector<FuzzBytes>(glyphs.charstrings.size()));
        glyf.clear();
        loca.clear();
        cff = MakeCffTable(glyphs);
    }

    FuzzBytes MakeKernTable(uint16_t left, uint16_t right, int16_t value) {
        FuzzBytes bytes;
        for (const uint16_t field : {0, 1, 0, 20, 1, 1, 6, 0, 0}) {  // one horizontal subtable of format 0 with one pair
            Append16(bytes, field);
        }
        Append16(bytes, left);
        Append16(bytes, right);
        AppendSigned(bytes, value);
        return bytes;
    }

    FuzzBytes MakePairPositioningTable(uint16_t left, uint16_t right, int16_t value) {
        FuzzBytes bytes = PositioningHead();
        for (const uint16_t field : {1, 18, 4, 0, 1, 12}) {  // format 1, the coverage, an advance alone, one set of pairs
            Append16(bytes, field);
        }
        Append16(bytes, 1);
        Append16(bytes, right);
        AppendSigned(bytes, value);
        for (const uint16_t field : {uint16_t{1}, uint16_t{1}, left}) {  // the coverage
            Append16(bytes, field);
        }
        return bytes;
    }

    FuzzBytes MakeClassPositioningTable(uint16_t left, uint16_t right, int16_t value) {
        FuzzBytes bytes = PositioningHead();
        for (const uint16_t field : {2, 24, 4, 0, 30, 38, 2, 2, 0, 0, 0}) {  // format 2, the coverage, the classes, 2 x 2 records
            Append16(bytes, field);
        }
        AppendSigned(bytes, value);                                      // of the classes 1 and 1
        for (const uint16_t field : {uint16_t{1}, uint16_t{1}, left}) {  // the coverage
            Append16(bytes, field);
        }
        for (const uint16_t field : {uint16_t{1}, left, uint16_t{1}, uint16_t{1}}) {  // the class of the first glyph, as a list
            Append16(bytes, field);
        }
        for (const uint16_t field : {uint16_t{2}, uint16_t{1}, right, right, uint16_t{1}}) {  // and of the second, as a range
            Append16(bytes, field);
        }
        return bytes;
    }

    FuzzBytes MakeNameTable(StringView family) {
        FuzzBytes bytes;
        const auto length = static_cast<uint16_t>(2 * family.size());
        for (const uint16_t field : {uint16_t{0}, uint16_t{1}, uint16_t{18}, uint16_t{3}, uint16_t{1}, uint16_t{0x409}, uint16_t{1}, length, uint16_t{0}}) {
            Append16(bytes, field);
        }
        for (const char letter : family) {
            Append16(bytes, static_cast<uint8_t>(letter));
        }
        return bytes;
    }

    void PutFontU16(FuzzBytes& bytes, size_t offset, uint16_t value) {
        bytes[offset] = static_cast<uint8_t>(value >> 8);
        bytes[offset + 1] = static_cast<uint8_t>(value & 0xFF);
    }

    void PutFontU32(FuzzBytes& bytes, size_t offset, uint32_t value) {
        PutFontU16(bytes, offset, static_cast<uint16_t>(value >> 16));
        PutFontU16(bytes, offset + 2, static_cast<uint16_t>(value & 0xFFFF));
    }

    FuzzBytes MakeSimpleGlyph(const Vector<Vector<FontSeedPoint>>& contours) {
        FuzzBytes bytes;
        AppendGlyphHeader(bytes, static_cast<int>(contours.size()));
        int last = -1;
        for (const auto& contour : contours) {
            last += static_cast<int>(contour.size());
            AppendSigned(bytes, last);
        }
        Append16(bytes, 0);  // no instructions
        // Every coordinate is a word, so a flag says only whether the point is on the curve
        for (const auto& contour : contours) {
            for (const FontSeedPoint& point : contour) {
                bytes.push_back(point.onCurve ? kOnCurve : 0);
            }
        }
        for (const auto axis : {&FontSeedPoint::x, &FontSeedPoint::y}) {
            int previous = 0;
            for (const auto& contour : contours) {
                for (const FontSeedPoint& point : contour) {
                    AppendSigned(bytes, point.*axis - previous);
                    previous = point.*axis;
                }
            }
        }
        return bytes;
    }

    FuzzBytes MakeCompositeGlyph(const Vector<FontSeedComponent>& parts) {
        FuzzBytes bytes;
        AppendGlyphHeader(bytes, -1);
        for (size_t i = 0; i < parts.size(); ++i) {
            Append16(bytes, static_cast<uint16_t>(kOffsetsInWords | (i + 1 < parts.size() ? kMoreComponents : 0)));
            Append16(bytes, parts[i].glyph);
            AppendSigned(bytes, parts[i].dx);
            AppendSigned(bytes, parts[i].dy);
        }
        return bytes;
    }

    FuzzBytes MakeSegmentCharacterMap(const Vector<FontSeedSegment>& segments) {
        Vector<FontSeedSegment> all = segments;
        all.push_back({0xFFFF, 0xFFFF, 0});
        const auto count = static_cast<uint16_t>(all.size());
        uint16_t power = 1;
        uint16_t exponent = 0;
        while (power * 2 <= count) {
            power = static_cast<uint16_t>(power * 2);
            ++exponent;
        }

        FuzzBytes bytes;
        Append16(bytes, 0);  // version
        Append16(bytes, 1);  // one record: Windows, Unicode BMP
        Append16(bytes, 3);
        Append16(bytes, 1);
        Append32(bytes, 12);

        Append16(bytes, 4);
        Append16(bytes, static_cast<uint16_t>(16 + 8 * count));
        Append16(bytes, 0);  // language
        Append16(bytes, static_cast<uint16_t>(2 * count));
        Append16(bytes, static_cast<uint16_t>(2 * power));
        Append16(bytes, exponent);
        Append16(bytes, static_cast<uint16_t>(2 * (count - power)));
        for (const FontSeedSegment& segment : all) {
            Append16(bytes, segment.last);
        }
        Append16(bytes, 0);  // pad
        for (const FontSeedSegment& segment : all) {
            Append16(bytes, segment.first);
        }
        // The delta that takes the first code to its glyph; the closing segment maps to the glyph 0
        for (const FontSeedSegment& segment : all) {
            AppendSigned(bytes, segment.glyph - segment.first);
        }
        for (size_t i = 0; i < all.size(); ++i) {
            Append16(bytes, 0);  // range offset
        }
        return bytes;
    }

    FuzzBytes MakeGroupCharacterMap(const Vector<FontSeedSegment>& groups) {
        FuzzBytes bytes;
        for (const uint16_t field : {0, 1, 3, 10}) {  // version, one record: Windows, full Unicode
            Append16(bytes, field);
        }
        Append32(bytes, 12);
        Append16(bytes, 12);  // format
        Append16(bytes, 0);
        Append32(bytes, static_cast<uint32_t>(16 + 12 * groups.size()));
        Append32(bytes, 0);  // language
        Append32(bytes, static_cast<uint32_t>(groups.size()));
        for (const FontSeedSegment& group : groups) {
            Append32(bytes, group.first);
            Append32(bytes, group.last);
            Append32(bytes, group.glyph);
        }
        return bytes;
    }

    void FontSeed::SetGlyphs(const Vector<FuzzBytes>& glyphs) {
        glyf.clear();
        loca.clear();
        hmtx.clear();
        for (const FuzzBytes& glyph : glyphs) {
            Append16(loca, static_cast<uint16_t>(glyf.size() / 2));
            glyf.insert(glyf.end(), glyph.begin(), glyph.end());
            glyf.resize((glyf.size() + 1) & ~size_t{1}, uint8_t{0});  // a short offset counts words
            Append16(hmtx, kAdvance);
            Append16(hmtx, 0);
        }
        Append16(loca, static_cast<uint16_t>(glyf.size() / 2));
        PutFontU16(maxp, 4, static_cast<uint16_t>(glyphs.size()));
        PutFontU16(hhea, 34, static_cast<uint16_t>(glyphs.size()));
    }

    FuzzBytes FontSeed::Build() const {
        return BuildAt(*this, 0);
    }

    FuzzBytes FontSeed::BuildCollection() const {
        constexpr uint32_t kFontStart = 16;
        FuzzBytes collection;
        for (const char letter : {'t', 't', 'c', 'f'}) {
            collection.push_back(static_cast<uint8_t>(letter));
        }
        Append32(collection, kVersion1);
        Append32(collection, 1);  // fonts
        Append32(collection, kFontStart);
        const FuzzBytes font = BuildAt(*this, kFontStart);
        collection.insert(collection.end(), font.begin(), font.end());
        return collection;
    }

    FontSeed MakeFontSeed() {
        FontSeed seed;
        seed.head.resize(kHeadSize, uint8_t{0});
        PutFontU32(seed.head, 0, kVersion1);
        PutFontU32(seed.head, 12, kHeadMagic);
        PutFontU16(seed.head, 18, kUnitsPerEm);
        seed.hhea.resize(kHheaSize, uint8_t{0});
        PutFontU32(seed.hhea, 0, kVersion1);
        PutFontU16(seed.hhea, 4, static_cast<uint16_t>(kAscent));
        PutFontU16(seed.hhea, 6, static_cast<uint16_t>(kDescent));
        seed.maxp.resize(kMaxpSize, uint8_t{0});
        PutFontU32(seed.maxp, 0, kVersion1);

        const FuzzBytes square = MakeSimpleGlyph({{{50, 0}, {50, 700}, {550, 700}, {550, 0}}});
        const FuzzBytes triangle = MakeSimpleGlyph({{{0, 0}, {300, 700}, {600, 0}}});
        seed.SetGlyphs({square, triangle, FuzzBytes(), MakeCompositeGlyph({{1, 0, 0}, {1, 100, 0}})});
        seed.cmap = MakeSegmentCharacterMap({{' ', ' ', 2}, {'A', 'A', 1}, {'B', 'B', 3}});
        return seed;
    }

    void AddFontSeeds(Vector<FuzzSeedFile>& seeds) {
        constexpr const char* kFontFolder = "font";

        FontSeed seed = MakeFontSeed();
        seeds.push_back({kFontFolder, "truetype.ttf", seed.Build()});
        seeds.push_back({kFontFolder, "collection.ttc", seed.BuildCollection()});

        seed.kern = MakeKernTable(1, 3, -100);
        seed.gpos = MakePairPositioningTable(1, 3, -70);
        seed.name = MakeNameTable("Seed");
        seeds.push_back({kFontFolder, "truetype-pairs.ttf", seed.Build()});

        seed.gpos = MakeClassPositioningTable(1, 3, -70);
        seed.cmap = MakeGroupCharacterMap({{' ', ' ', 2}, {'A', 'A', 1}, {'B', 'B', 3}});
        seeds.push_back({kFontFolder, "truetype-classes.ttf", seed.Build()});

        FontSeed outlines = MakeFontSeed();
        outlines.SetCffGlyphs(MakeCffGlyphs());
        seeds.push_back({kFontFolder, "cff.otf", outlines.Build()});

        CffSeed cid = MakeCffGlyphs();
        cid.glyphDicts.resize(cid.charstrings.size(), uint8_t{0});
        outlines.SetCffGlyphs(cid);
        seeds.push_back({kFontFolder, "cff-cid.otf", outlines.Build()});
    }

}  // namespace BECore::Fuzz
