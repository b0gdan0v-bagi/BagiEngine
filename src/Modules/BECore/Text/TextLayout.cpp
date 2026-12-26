#include "TextLayout.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontChain.h>
#include <BECore/Text/Utf8.h>

namespace BECore {

    namespace {

        constexpr float kEpsilon = 0.01f;
        constexpr int kTabWidthInSpaces = 4;
        constexpr char32_t kEllipsis = 0x2026;
        constexpr int kDotsInAnEllipsis = 3;
        constexpr float kMinAutoFitSize = 1.0f;  // pixels: `minFontSize` is data and may be zero or negative

        struct Item {
            char32_t codePoint = 0;
            uint32_t glyph = 0;
            float advance = 0.0f;
            uint8_t font = 0;  // of the chain
            bool space = false;
            bool newline = false;
        };

        struct Line {
            ArenaVector<Item> items;  ///< what is drawn: no trailing spaces
            float width = 0.0f;
        };

        float SumAdvances(const ArenaVector<Item>& items) {
            float width = 0.0f;
            for (const Item& item : items) {
                width += item.advance;
            }
            return width;
        }

        Item MakeItem(const FontChain& chain, char32_t codePoint, FontChain::Glyph glyph, float fontSize) {
            Item item;
            item.codePoint = codePoint;
            item.font = glyph.font;
            item.glyph = glyph.glyph;
            item.advance = chain.GetFont(glyph.font).GetAdvance(glyph.glyph, fontSize);
            return item;
        }

        /// The one place where the code points of a text become (font, glyph, advance), one for one: shaping would replace it
        ArenaVector<Item> BuildItems(const FontChain& chain, StringView text, float fontSize) {
            ArenaVector<Item> items;
            items.reserve(text.size());  // a code point takes at least one byte
            const Font& primary = chain.Primary();
            const FontChain::Glyph space{0, primary.ResolveGlyph(U' ')};
            const FontChain::Glyph tab{0, primary.FindGlyph(U' ')};
            size_t pos = 0;
            while (pos < text.size()) {
                const char32_t codePoint = Utf8::DecodeNext(text, pos);
                if (codePoint == U'\r') {
                    continue;
                }
                Item item;
                if (codePoint == U'\n') {
                    item.codePoint = codePoint;
                    item.newline = true;
                } else if (codePoint == U'\t') {
                    item = MakeItem(chain, codePoint, tab, fontSize);
                    item.space = true;
                    item.advance *= static_cast<float>(kTabWidthInSpaces);
                } else if (codePoint == U' ') {
                    item = MakeItem(chain, codePoint, space, fontSize);
                    item.space = true;
                } else {
                    item = MakeItem(chain, codePoint, chain.Resolve(codePoint), fontSize);
                }
                items.push_back(item);
            }
            // Kerning moves the second glyph of a pair, so it adds to the advance of the first; a font knows nothing of another font's glyphs
            for (size_t i = 0; i + 1 < items.size(); ++i) {
                if (!items[i].newline && !items[i + 1].newline && items[i].font == items[i + 1].font) {
                    items[i].advance += chain.GetFont(items[i].font).GetKerning(items[i].glyph, items[i + 1].glyph, fontSize);
                }
            }
            return items;
        }

        /// Cuts the items into lines; spaces at a break and at the end of a line are not part of the line
        ArenaVector<Line> BreakIntoLines(const ArenaVector<Item>& items, float maxWidth, bool wrap) {
            ArenaVector<Line> lines;
            const size_t count = items.size();
            if (count == 0) {
                return lines;
            }
            const bool limited = wrap && maxWidth > 0.0f;
            size_t newlines = 0;
            for (const Item& item : items) {
                newlines += item.newline ? 1 : 0;
            }
            lines.reserve(newlines + 1);

            const auto finishLine = [&](size_t begin, size_t end) {
                while (end > begin && items[end - 1].space) {
                    --end;
                }
                Line line;
                line.items.assign(items.begin() + static_cast<ptrdiff_t>(begin), items.begin() + static_cast<ptrdiff_t>(end));
                line.width = SumAdvances(line.items);
                lines.push_back(std::move(line));
            };

            size_t begin = 0;
            while (true) {
                float x = 0.0f;
                bool seenInk = false;
                size_t lastSpace = count;  // a space after some ink on this line: a place where the line may break
                size_t pos = begin;
                bool hardBreak = false;
                bool softBreak = false;
                size_t next = count;

                for (; pos < count; ++pos) {
                    const Item& item = items[pos];
                    if (item.newline) {
                        hardBreak = true;
                        next = pos + 1;
                        break;
                    }
                    if (limited && !item.space && seenInk && x + item.advance > maxWidth + kEpsilon) {
                        softBreak = true;
                        if (lastSpace != count) {
                            next = lastSpace + 1;
                            while (next < count && items[next].space) {
                                ++next;
                            }
                            pos = lastSpace;
                        } else {
                            next = pos;  // one word that is too wide: break inside it
                        }
                        break;
                    }
                    if (item.space) {
                        if (seenInk) {
                            lastSpace = pos;
                        }
                    } else {
                        seenInk = true;
                    }
                    x += item.advance;
                }

                finishLine(begin, pos);
                if (hardBreak) {
                    begin = next;
                    if (begin >= count) {
                        finishLine(count, count);  // the text ends with a newline: an empty last line
                        break;
                    }
                } else if (softBreak) {
                    begin = next;
                } else {
                    break;
                }
            }
            return lines;
        }

        /// The glyphs of an ellipsis: U+2026, or three dots when no font of the chain has such a character
        ArenaVector<Item> BuildEllipsis(const FontChain& chain, float fontSize) {
            ArenaVector<Item> ellipsis;
            ellipsis.reserve(static_cast<size_t>(kDotsInAnEllipsis));
            if (const Optional<FontChain::Glyph> glyph = chain.Find(kEllipsis)) {
                ellipsis.push_back(MakeItem(chain, kEllipsis, *glyph, fontSize));
                return ellipsis;
            }
            const Item dot = MakeItem(chain, U'.', chain.Resolve(U'.'), fontSize);
            for (int i = 0; i < kDotsInAnEllipsis; ++i) {
                ellipsis.push_back(dot);
            }
            return ellipsis;
        }

        /// Takes characters off the end of the line until the ellipsis fits behind it
        void EndWithEllipsis(Line& line, const ArenaVector<Item>& ellipsis, float maxWidth) {
            const float ellipsisWidth = SumAdvances(ellipsis);
            while (!line.items.empty() && (line.width + ellipsisWidth > maxWidth + kEpsilon || line.items.back().space)) {
                line.width -= line.items.back().advance;
                line.items.pop_back();
            }
            for (const Item& item : ellipsis) {
                line.items.push_back(item);
            }
            line.width = SumAdvances(line.items);
        }

        struct Laid {
            ArenaVector<Line> lines;
            bool truncated = false;
        };

        Laid LayoutLines(const FontChain& chain, StringView text, float fontSize, const TextLayoutOptions& options, bool ellipsize) {
            Laid laid;
            laid.lines = BreakIntoLines(BuildItems(chain, text, fontSize), options.maxWidth, options.wrap);
            if (!ellipsize) {
                return laid;
            }

            const FontVerticalMetrics metrics = chain.Primary().GetVerticalMetrics(fontSize);
            const float lineHeight = metrics.LineHeight() * options.lineSpacing;
            size_t maxLines = laid.lines.size();
            if (options.maxHeight > 0.0f && lineHeight > 0.0f) {
                maxLines = std::max<size_t>(1, static_cast<size_t>((options.maxHeight + kEpsilon) / lineHeight));
            }
            const bool droppedLines = laid.lines.size() > maxLines;
            if (droppedLines) {
                laid.lines.resize(maxLines);
            }

            const ArenaVector<Item> ellipsis = BuildEllipsis(chain, fontSize);
            for (size_t i = 0; i < laid.lines.size(); ++i) {
                Line& line = laid.lines[i];
                const bool tooWide = options.maxWidth > 0.0f && line.width > options.maxWidth + kEpsilon;
                const bool lastOfCutText = droppedLines && i + 1 == laid.lines.size();
                if (tooWide || lastOfCutText) {
                    EndWithEllipsis(line, ellipsis, options.maxWidth > 0.0f ? options.maxWidth : line.width + SumAdvances(ellipsis));
                    laid.truncated = true;
                }
            }
            return laid;
        }

        bool Fits(const Laid& laid, float lineHeight, const TextLayoutOptions& options) {
            for (const Line& line : laid.lines) {
                if (options.maxWidth > 0.0f && line.width > options.maxWidth + kEpsilon) {
                    return false;
                }
            }
            return options.maxHeight <= 0.0f || static_cast<float>(laid.lines.size()) * lineHeight <= options.maxHeight + kEpsilon;
        }

        void Assemble(const FontChain& chain, Laid laid, float fontSize, const TextLayoutOptions& options, TextLayoutResult& result) {
            result.Clear();
            size_t glyphTotal = 0;
            for (const Line& line : laid.lines) {
                glyphTotal += line.items.size();
            }
            result.glyphs.reserve(glyphTotal);
            result.lines.reserve(laid.lines.size());
            const FontVerticalMetrics metrics = chain.Primary().GetVerticalMetrics(fontSize);
            result.fontSize = fontSize;
            result.lineHeight = metrics.LineHeight() * options.lineSpacing;
            result.truncated = laid.truncated;
            result.height = static_cast<float>(laid.lines.size()) * result.lineHeight;
            for (const Line& line : laid.lines) {
                result.width = std::max(result.width, line.width);
            }

            const float alignWidth = options.maxWidth > 0.0f ? options.maxWidth : result.width;
            float baseline = metrics.ascent;
            for (const Line& line : laid.lines) {
                TextLine textLine;
                textLine.firstGlyph = static_cast<uint32_t>(result.glyphs.size());
                textLine.width = line.width;
                textLine.baseline = baseline;
                switch (options.align) {
                    case TextAlign::Left:
                        textLine.x = 0.0f;
                        break;
                    case TextAlign::Center:
                        textLine.x = (alignWidth - line.width) * 0.5f;
                        break;
                    case TextAlign::Right:
                        textLine.x = alignWidth - line.width;
                        break;
                }
                float pen = textLine.x;
                for (const Item& item : line.items) {
                    const float y = baseline + chain.GetBaselineShift(item.font) * fontSize;
                    result.glyphs.push_back({item.codePoint, item.glyph, pen, y, item.font});
                    result.fontMask |= static_cast<uint8_t>(1u << item.font);
                    pen += item.advance;
                }
                textLine.glyphCount = static_cast<uint32_t>(result.glyphs.size()) - textLine.firstGlyph;
                result.lines.push_back(textLine);
                baseline += result.lineHeight;
            }

            result.overflowed = (options.maxWidth > 0.0f && result.width > options.maxWidth + kEpsilon) || (options.maxHeight > 0.0f && result.height > options.maxHeight + kEpsilon);
        }

    }  // namespace

    TextLayoutResult TextLayout::Layout(const FontChain& chain, StringView utf8, const TextLayoutOptions& options) {
        TextLayoutResult result;
        Layout(chain, utf8, options, result);
        return result;
    }

    TextLayoutResult TextLayout::Layout(const Font& font, StringView utf8, const TextLayoutOptions& options) {
        return Layout(FontChain(font), utf8, options);
    }

    void TextLayout::Layout(const Font& font, StringView utf8, const TextLayoutOptions& options, TextLayoutResult& into) {
        Layout(FontChain(font), utf8, options, into);
    }

    void TextLayout::Layout(const FontChain& chain, StringView utf8, const TextLayoutOptions& options, TextLayoutResult& into) {
        BE_PROFILE_SCOPE("TextLayout::Layout");
        if (chain.Empty() || options.fontSize <= 0.0f) {
            into.Clear();
            return;
        }

        const ScratchScope scratch;  // the items and lines are temporaries of this call; TextLayoutResult is built on the heap
        float fontSize = options.fontSize;
        bool ellipsize = options.overflow == TextOverflow::Ellipsis;

        if (options.overflow == TextOverflow::AutoFit && (options.maxWidth > 0.0f || options.maxHeight > 0.0f)) {
            const auto fitsAt = [&](float size) {
                const float lineHeight = chain.Primary().GetVerticalMetrics(size).LineHeight() * options.lineSpacing;
                const ScratchScope probe;  // each probe of the search gives its lines back
                return Fits(LayoutLines(chain, utf8, size, options, false), lineHeight, options);
            };
            const float smallest = std::min(std::max(kMinAutoFitSize, options.minFontSize), options.fontSize);
            if (!fitsAt(options.fontSize)) {
                // The largest whole size in [smallest, fontSize) that fits; the sizes are whole so that the atlas stays small
                int low = static_cast<int>(std::ceil(smallest));
                int high = static_cast<int>(std::ceil(options.fontSize)) - 1;
                int best = -1;
                while (low <= high) {
                    const int middle = low + (high - low) / 2;
                    if (fitsAt(static_cast<float>(middle))) {
                        best = middle;
                        low = middle + 1;
                    } else {
                        high = middle - 1;
                    }
                }
                if (best >= 0) {
                    fontSize = static_cast<float>(best);
                } else {
                    fontSize = smallest;
                    ellipsize = true;  // even the smallest size is too big: cut what is left
                }
            }
        }

        Assemble(chain, LayoutLines(chain, utf8, fontSize, options, ellipsize), fontSize, options, into);
    }

}  // namespace BECore
