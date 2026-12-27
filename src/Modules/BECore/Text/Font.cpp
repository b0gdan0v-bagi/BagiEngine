#include "Font.h"

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Profiler/Alloc/AllocRouting.h>
#include <BECore/Text/FontCheck.h>
#include <BECore/Text/Utf8.h>
#include <Generated/Font.gen.hpp>

namespace BECore {

    namespace {

        /// The arena that stb_truetype takes its memory from on this thread, null outside a StbScratchGuard
        LinearArena*& StbArena() {
            static thread_local LinearArena* arena = nullptr;
            return arena;
        }

        void* StbAllocate(size_t size) {
            if (LinearArena* arena = StbArena()) {
                return arena->Allocate(size);
            }
            return AllocRouting::Malloc(AllocSource::Stb, size);
        }

        /// Under a guard the block is in the arena, which takes it back when the guard's scope ends. Every stb call frees what it allocated before
        /// it returns (the rasterizer's edges and scanline, the outline's vertices), so no block made under a guard is freed outside it, nor the reverse
        void StbRelease(void* pointer) {
            if (StbArena() == nullptr) {
                AllocRouting::Free(AllocSource::Stb, pointer);
            }
        }

        /// Around every stb call that can allocate: its temporaries come from the thread's scratch arena and are given back at the end of the scope
        class StbScratchGuard {
        public:
            StbScratchGuard() : _previous(StbArena()) {
                StbArena() = &_scope.GetArena();
            }
            ~StbScratchGuard() {
                StbArena() = _previous;
            }
            StbScratchGuard(const StbScratchGuard&) = delete;
            StbScratchGuard& operator=(const StbScratchGuard&) = delete;

        private:
            ScratchScope _scope;
            LinearArena* _previous;
        };

    }  // namespace

}  // namespace BECore

// The one translation unit that holds the stb_truetype implementation (src/Modules/stb/README.md). The functions stay
// internal to it, so they cannot clash with the copy inside ImGui. Its allocations go to the scratch arena inside a StbScratchGuard and through
// AllocRouting (the allocation tracker sees them) outside one.
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#define STBTT_malloc(size, userData) ((void)(userData), ::BECore::StbAllocate((size)))
#define STBTT_free(ptr, userData) ((void)(userData), ::BECore::StbRelease((ptr)))
// The parser asserts on what a file may hold (a format or a flag it does not read) and handles the case right after, so no input may abort a Debug build
#define STBTT_assert(x) ((void)0)
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wold-style-cast"
#pragma clang diagnostic ignored "-Wsign-conversion"
#pragma clang diagnostic ignored "-Wcast-qual"
#endif
#include <stb_truetype.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

namespace BECore {

    namespace {

        constexpr char32_t kQuestionMark = U'?';
        constexpr char32_t kReplacementCharacter = 0xFFFD;
        // The 'name' table id of the font family ("PT Sans"), and the size of one UTF-16 unit in it
        constexpr int kFamilyNameId = 1;
        constexpr int kUtf16UnitBytes = 2;
        constexpr int kByteBits = 8;
        // A glyph box with a longer side than this comes from a lying glyph header, and its picture would be sized by it
        constexpr float kMaxGlyphBoxEms = 16.0f;
        // What rounding a box out to whole pixels may add to a side
        constexpr float kGlyphBoxRounding = 2.0f;

    }  // namespace

    struct Font::Impl {
        stbtt_fontinfo info{};
        bool hasFamilyName = false;  // the 'name' table passed the check

        /// The index the parser may be given: it reads the metrics of one past the glyphs outside their table
        [[nodiscard]] int KnownGlyph(uint32_t glyph) const {
            return glyph < static_cast<uint32_t>(info.numGlyphs) ? static_cast<int>(glyph) : 0;
        }
    };

    Font::Font() = default;
    Font::~Font() = default;

    IntrusivePtr<Font> Font::CreateFromMemory(PoolString name, Vector<uint8_t> data) {
        auto font = New<Font>();
        if (data.empty()) {
            font->SetFailed(name);
            return font;
        }
        font->_data = std::move(data);
        const auto tables = CheckFontData(Span<uint8_t>(font->_data.data(), font->_data.size()));
        if (!tables) {
            LOG_ERROR("Font: '{}' is refused: {}", name.ToStringView(), tables.error());
            font->SetFailed(name);
            return font;
        }
        font->_impl = MakeUnique<Impl>();
        const unsigned char* bytes = font->_data.data();
        const int offset = stbtt_GetFontOffsetForIndex(bytes, 0);
        if (offset < 0 || stbtt_InitFont(&font->_impl->info, bytes, offset) == 0) {
            LOG_ERROR("Font: '{}' is refused: stb_truetype cannot read it", name.ToStringView());
            font->SetFailed(name);
            return font;
        }
        // The parser reads these tables only where it has an offset for them
        if (!tables->kern) {
            font->_impl->info.kern = 0;
        }
        if (!tables->gpos) {
            font->_impl->info.gpos = 0;
        }
        font->_impl->hasFamilyName = tables->name;
        font->_path = name;
        font->_state = ResourceState::Loaded;
        return font;
    }

    void Font::SetFailed(PoolString name) {
        _path = name;
        _data.clear();
        _impl.reset();
        _state = ResourceState::Failed;
    }

    ResourceState Font::GetState() const {
        return _state;
    }

    PoolString Font::GetPath() const {
        return _path;
    }

    String Font::GetFamilyName() const {
        String family;
        if (!_impl || !_impl->hasFamilyName) {
            return family;
        }
        int length = 0;
        // The Windows entry is UTF-16 big endian (only the Basic Multilingual Plane is read: a family name outside it would be a surprise)
        const char* name = stbtt_GetFontNameString(&_impl->info, &length, STBTT_PLATFORM_ID_MICROSOFT, STBTT_MS_EID_UNICODE_BMP, STBTT_MS_LANG_ENGLISH, kFamilyNameId);
        if (name != nullptr && length >= kUtf16UnitBytes) {
            for (int i = 0; i + 1 < length; i += kUtf16UnitBytes) {
                const auto high = static_cast<char32_t>(static_cast<unsigned char>(name[i]));
                const auto low = static_cast<char32_t>(static_cast<unsigned char>(name[i + 1]));
                Utf8::Append(family, (high << kByteBits) | low);
            }
            return family;
        }
        // The Macintosh entry is one byte per character
        name = stbtt_GetFontNameString(&_impl->info, &length, STBTT_PLATFORM_ID_MAC, STBTT_MAC_EID_ROMAN, STBTT_MAC_LANG_ENGLISH, kFamilyNameId);
        if (name != nullptr) {
            family.assign(name, static_cast<size_t>(length));
        }
        return family;
    }

    uint64_t Font::GetMemoryUsage() const {
        return _data.size();
    }

    PoolString Font::GetTypeName() const {
        return "Font"_intern;
    }

    uint32_t Font::FindGlyph(char32_t codePoint) const {
        // The parser takes an int, and a negative one would index the file backwards
        if (!_impl || codePoint > Utf8::kMaxCodePoint) {
            return 0;
        }
        const int glyph = stbtt_FindGlyphIndex(&_impl->info, static_cast<int>(codePoint));
        return static_cast<uint32_t>(_impl->KnownGlyph(static_cast<uint32_t>(glyph)));
    }

    uint32_t Font::ResolveGlyph(char32_t codePoint) const {
        if (uint32_t glyph = FindGlyph(codePoint); glyph != 0) {
            return glyph;
        }
        if (uint32_t glyph = FindGlyph(kReplacementCharacter); glyph != 0) {
            return glyph;
        }
        return FindGlyph(kQuestionMark);
    }

    FontVerticalMetrics Font::GetVerticalMetrics(float fontSize) const {
        if (!_impl) {
            return {};
        }
        int ascent = 0;
        int descent = 0;
        int lineGap = 0;
        stbtt_GetFontVMetrics(&_impl->info, &ascent, &descent, &lineGap);
        const float scale = stbtt_ScaleForMappingEmToPixels(&_impl->info, fontSize);
        return {static_cast<float>(ascent) * scale, static_cast<float>(descent) * scale, static_cast<float>(lineGap) * scale};
    }

    float Font::GetAdvance(uint32_t glyph, float fontSize) const {
        if (!_impl) {
            return 0.0f;
        }
        int advance = 0;
        int leftSideBearing = 0;
        stbtt_GetGlyphHMetrics(&_impl->info, _impl->KnownGlyph(glyph), &advance, &leftSideBearing);
        return static_cast<float>(advance) * stbtt_ScaleForMappingEmToPixels(&_impl->info, fontSize);
    }

    float Font::GetKerning(uint32_t left, uint32_t right, float fontSize) const {
        if (!_impl) {
            return 0.0f;
        }
        const int kerning = stbtt_GetGlyphKernAdvance(&_impl->info, _impl->KnownGlyph(left), _impl->KnownGlyph(right));
        return static_cast<float>(kerning) * stbtt_ScaleForMappingEmToPixels(&_impl->info, fontSize);
    }

    GlyphBox Font::GetGlyphBox(uint32_t glyph, float fontSize) const {
        GlyphBox box;
        if (!_impl) {
            return box;
        }
        const float scale = stbtt_ScaleForMappingEmToPixels(&_impl->info, fontSize);
        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
        {
            const StbScratchGuard guard;  // a CFF outline is built (and freed) to measure it
            stbtt_GetGlyphBitmapBox(&_impl->info, _impl->KnownGlyph(glyph), scale, scale, &x0, &y0, &x1, &y1);
        }
        const float longestSide = fontSize * kMaxGlyphBoxEms + kGlyphBoxRounding;
        if (x1 <= x0 || y1 <= y0 || static_cast<float>(x1 - x0) > longestSide || static_cast<float>(y1 - y0) > longestSide) {
            return box;
        }
        box.width = static_cast<uint32_t>(x1 - x0);
        box.height = static_cast<uint32_t>(y1 - y0);
        box.offsetX = x0;
        box.offsetY = y0;
        return box;
    }

    void Font::RasterizeGlyphInto(uint32_t glyph, float fontSize, const GlyphBox& box, Span<uint8_t> coverage) const {
        ASSERT(coverage.size() == box.PixelCount(), "the buffer is the box's width * height bytes");
        std::fill(coverage.begin(), coverage.end(), uint8_t{0});
        if (!_impl || box.Empty()) {
            return;
        }
        const float scale = stbtt_ScaleForMappingEmToPixels(&_impl->info, fontSize);
        const StbScratchGuard guard;
        stbtt_MakeGlyphBitmap(&_impl->info, coverage.data(), static_cast<int>(box.width), static_cast<int>(box.height), static_cast<int>(box.width), scale, scale, _impl->KnownGlyph(glyph));
    }

    GlyphBitmap Font::RasterizeGlyph(uint32_t glyph, float fontSize) const {
        GlyphBitmap bitmap;
        const GlyphBox box = GetGlyphBox(glyph, fontSize);
        if (box.Empty()) {
            return bitmap;
        }
        bitmap.width = box.width;
        bitmap.height = box.height;
        bitmap.offsetX = box.offsetX;
        bitmap.offsetY = box.offsetY;
        bitmap.coverage.resize(box.PixelCount());
        RasterizeGlyphInto(glyph, fontSize, box, Span<uint8_t>(bitmap.coverage.data(), bitmap.coverage.size()));
        return bitmap;
    }

}  // namespace BECore
