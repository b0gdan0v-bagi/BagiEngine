#include "UICssParser.h"

#include <BECore/Config/XmlLineIndex.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIWebText.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr uint32_t kIdSpecificity = 1u << 16;
        constexpr uint32_t kClassSpecificity = 1u << 8;
        constexpr uint32_t kTagSpecificity = 1u;
        /// The most one field of `UICssSelector::specificity` holds: a longer count would carry into the field above
        constexpr uint32_t kMaxSpecificityField = 0xFF;
        constexpr StringView kImportantSuffix = "important";
        constexpr StringView kHtmlSource = "html";

        /// Line numbers of positions in one text
        class LineIndex {
        public:
            LineIndex(StringView text, uint32_t firstLine) : _begin(text.data()), _lines(text), _firstLine(firstLine) {}

            /// Line of the character at @p pointer, counted from the line the text starts on
            [[nodiscard]] uint32_t LineOf(const char* pointer) const {
                return static_cast<uint32_t>(_lines.LineAt(pointer - _begin)) + _firstLine - 1;
            }

        private:
            const char* _begin = nullptr;
            XmlLineIndex _lines;
            uint32_t _firstLine = 1;
        };

        /// The text with the comments replaced by spaces (line breaks stay, so line numbers do). @p unclosed gets where a comment that is never closed starts
        String StripComments(StringView css, Optional<size_t>& unclosed) {
            String out(css.data(), css.size());
            size_t i = 0;
            while (i + 1 < out.size()) {
                if (out[i] == '/' && out[i + 1] == '*') {
                    size_t end = out.find("*/", i + 2);
                    if (end == String::npos) {
                        unclosed = i;
                        end = out.size();
                    } else {
                        end += 2;
                    }
                    for (size_t j = i; j < end; ++j) {
                        if (out[j] != '\n') {
                            out[j] = ' ';
                        }
                    }
                    i = end;
                } else {
                    ++i;
                }
            }
            return out;
        }

        /// The index of the '}' that closes the '{' at @p open, or the end of the text when there is none
        size_t FindClosingBrace(StringView text, size_t open) {
            int depth = 0;
            char quote = 0;
            for (size_t i = open; i < text.size(); ++i) {
                const char c = text[i];
                if (quote != 0) {
                    if (c == quote) {
                        quote = 0;
                    }
                } else if (c == '"' || c == '\'') {
                    quote = c;
                } else if (c == '{') {
                    ++depth;
                } else if (c == '}') {
                    if (--depth == 0) {
                        return i;
                    }
                }
            }
            return text.size();
        }

        Optional<UICssPseudo> ParsePseudo(StringView name) {
            if (name == "hover") {
                return UICssPseudo::Hover;
            }
            if (name == "active") {
                return UICssPseudo::Active;
            }
            if (name == "disabled") {
                return UICssPseudo::Disabled;
            }
            if (name == "checked") {
                return UICssPseudo::Checked;
            }
            return std::nullopt;
        }

        /// How many simple selectors of each kind a selector has, for its specificity
        struct SpecificityCounts {
            uint32_t ids = 0;
            uint32_t classes = 0;  ///< pseudo-classes included
            uint32_t tags = 0;
        };

        /// Reads the compound that starts at @p pos, which is moved past it, and adds what it holds to @p counts; its combinator is the caller's. On failure @p why says what is outside
        /// the subset
        Optional<UICssCompound> ParseCompound(StringView text, size_t& pos, SpecificityCounts& counts, String& why) {
            UICssCompound compound;
            const char c = text[pos];
            if (c == '*') {
                ++pos;
            } else if (AsciiText::IsNameCharacter(c)) {
                const size_t start = pos;
                while (pos < text.size() && AsciiText::IsNameCharacter(text[pos])) {
                    ++pos;
                }
                compound.tag = AsciiText::ToLowerString(text.substr(start, pos - start));
                ++counts.tags;
            }
            bool any = !compound.tag.empty() || c == '*';
            while (pos < text.size() && !UIWebText::IsSpace(text[pos]) && text[pos] != '>') {
                const char marker = text[pos];
                if (marker == '[') {
                    why = "an attribute selector";
                    return std::nullopt;
                }
                if (marker != '#' && marker != '.' && marker != ':') {
                    why = Format("the character '{}'", marker);
                    return std::nullopt;
                }
                ++pos;
                if (marker == ':' && pos < text.size() && text[pos] == ':') {
                    why = "a pseudo-element";
                    return std::nullopt;
                }
                const size_t start = pos;
                while (pos < text.size() && AsciiText::IsNameCharacter(text[pos])) {
                    ++pos;
                }
                const StringView name = text.substr(start, pos - start);
                if (name.empty()) {
                    why = "an empty name";
                    return std::nullopt;
                }
                if (marker == '#') {
                    compound.id = String(name);
                    ++counts.ids;
                } else if (marker == '.') {
                    compound.classes.push_back(String(name));
                    ++counts.classes;
                } else {
                    const auto pseudo = ParsePseudo(AsciiText::ToLowerString(name));
                    if (!pseudo) {
                        why = Format("the pseudo-class ':{}'", String(name).c_str());
                        return std::nullopt;
                    }
                    compound.pseudo = *pseudo;
                    ++counts.classes;
                }
                any = true;
            }
            if (!any) {
                why = "an empty selector";
                return std::nullopt;
            }
            return compound;
        }

        /// Reads one selector. On failure @p why says what is outside the subset
        Optional<UICssSelector> ParseSelector(StringView text, String& why) {
            if (text.size() > UICssParser::kMaxSelectorBytes) {
                why = Format("a selector longer than {} bytes", UICssParser::kMaxSelectorBytes);
                return std::nullopt;
            }
            UICssSelector selector;
            SpecificityCounts counts;
            size_t pos = 0;
            UICssCombinator pending = UICssCombinator::None;
            while (pos < text.size()) {
                const bool spaced = UIWebText::IsSpace(text[pos]);
                while (pos < text.size() && UIWebText::IsSpace(text[pos])) {
                    ++pos;
                }
                if (pos >= text.size()) {
                    break;
                }
                if (spaced && !selector.compounds.empty() && pending == UICssCombinator::None) {
                    pending = UICssCombinator::Descendant;
                }
                const char c = text[pos];
                if (c == '>') {
                    pending = UICssCombinator::Child;
                    ++pos;
                    continue;
                }
                if (c == '+' || c == '~') {
                    why = Format("the combinator '{}'", c);
                    return std::nullopt;
                }

                Optional<UICssCompound> compound = ParseCompound(text, pos, counts, why);
                if (!compound) {
                    return std::nullopt;
                }
                compound->combinator = selector.compounds.empty() ? UICssCombinator::None : pending;
                pending = UICssCombinator::None;
                if (selector.compounds.size() >= UICssParser::kMaxSelectorParts) {
                    why = Format("a selector of more than {} parts", UICssParser::kMaxSelectorParts);
                    return std::nullopt;
                }
                selector.compounds.push_back(std::move(*compound));
            }
            if (selector.compounds.empty()) {
                why = "an empty selector";
                return std::nullopt;
            }
            for (size_t i = 0; i + 1 < selector.compounds.size(); ++i) {
                if (selector.compounds[i].pseudo != UICssPseudo::None) {
                    why = "a pseudo-class that is not on the last part of the selector";
                    return std::nullopt;
                }
            }
            selector.specificity = std::min(counts.ids, kMaxSpecificityField) * kIdSpecificity + std::min(counts.classes, kMaxSpecificityField) * kClassSpecificity +
                                   std::min(counts.tags, kMaxSpecificityField) * kTagSpecificity;
            return selector;
        }

        /// "16/9", "16 / 9" or "1.5"
        Optional<float> ParseRatio(StringView text) {
            const size_t slash = text.find('/');
            if (slash == StringView::npos) {
                return UIText::ParseFiniteFloat(text);
            }
            const auto numerator = UIText::ParseFiniteFloat(text.substr(0, slash));
            const auto denominator = UIText::ParseFiniteFloat(text.substr(slash + 1));
            if (!numerator || !denominator || *denominator <= 0.0f) {
                return std::nullopt;
            }
            return *numerator / *denominator;
        }

        /// One media query: `screen and (orientation: portrait) and (min-width: 600px)`. On failure @p why says what is outside the subset
        Optional<UIVariantCondition> ParseMediaQuery(StringView query, String& why) {
            UIVariantCondition condition;
            for (const StringView word : UIWebText::SplitWords(query)) {
                const String lower = AsciiText::ToLowerString(word);
                if (lower == "and" || lower == "screen" || lower == "all") {
                    continue;
                }
                if (lower.front() != '(' || lower.back() != ')') {
                    why = Format("the media query part '{}'", String(word).c_str());
                    return std::nullopt;
                }
                const StringView feature = StringView(lower).substr(1, lower.size() - 2);
                const size_t colon = feature.find(':');
                if (colon == StringView::npos) {
                    why = Format("the media feature '{}' without a value", String(feature).c_str());
                    return std::nullopt;
                }
                const String name(UIWebText::TrimSpace(feature.substr(0, colon)));
                const StringView value = UIWebText::TrimSpace(feature.substr(colon + 1));
                if (name == "orientation") {
                    if (value == "portrait") {
                        condition.orientation = UIOrientation::Portrait;
                    } else if (value == "landscape") {
                        condition.orientation = UIOrientation::Landscape;
                    } else {
                        why = Format("the orientation '{}'", String(value).c_str());
                        return std::nullopt;
                    }
                    continue;
                }
                const bool isAspect = name == "aspect-ratio" || name == "min-aspect-ratio" || name == "max-aspect-ratio";
                const Optional<float> number = isAspect ? ParseRatio(value) : UIWebText::ParsePixels(value);
                if (!number) {
                    why = Format("the value '{}' of '{}'", String(value).c_str(), name.c_str());
                    return std::nullopt;
                }
                if (name == "min-width") {
                    condition.minWidth = *number;
                } else if (name == "max-width") {
                    condition.maxWidth = *number;
                } else if (name == "width") {
                    condition.minWidth = condition.maxWidth = *number;
                } else if (name == "min-height") {
                    condition.minHeight = *number;
                } else if (name == "max-height") {
                    condition.maxHeight = *number;
                } else if (name == "height") {
                    condition.minHeight = condition.maxHeight = *number;
                } else if (name == "min-aspect-ratio") {
                    condition.minAspect = *number;
                } else if (name == "max-aspect-ratio") {
                    condition.maxAspect = *number;
                } else if (name == "aspect-ratio") {
                    condition.minAspect = condition.maxAspect = *number;
                } else {
                    why = Format("the media feature '{}'", name.c_str());
                    return std::nullopt;
                }
            }
            return condition;
        }

        Vector<UICssDeclaration> ReadDeclarations(StringView body, const LineIndex& lines, uint32_t sourceId, StringView sourceName, UIWebReport& report) {
            Vector<UICssDeclaration> declarations;
            for (const StringView part : UIWebText::SplitTopLevel(body, ';')) {
                if (part.empty()) {
                    continue;
                }
                if (declarations.size() >= UICssParser::kMaxDeclarationsPerRule) {
                    report.AddOnce(sourceName, lines.LineOf(part.data()), Format("more than {} declarations in one block: the rest are left out", UICssParser::kMaxDeclarationsPerRule));
                    break;
                }
                const size_t colon = part.find(':');
                if (colon == StringView::npos) {
                    report.AddOnce(sourceName, lines.LineOf(part.data()), Format("'{}' is left out: a declaration is 'property: value'", UIText::Excerpt(part).c_str()));
                    continue;
                }
                UICssDeclaration declaration;
                declaration.property = AsciiText::ToLowerString(UIWebText::TrimSpace(part.substr(0, colon)));
                StringView value = UIWebText::TrimSpace(part.substr(colon + 1));
                // "... !important", also written "! important"
                const size_t bang = value.rfind('!');
                if (bang != StringView::npos && AsciiText::ToLowerString(UIWebText::TrimSpace(value.substr(bang + 1))) == kImportantSuffix) {
                    declaration.important = true;
                    value = UIWebText::TrimSpace(value.substr(0, bang));
                }
                declaration.value = String(value);
                declaration.line = lines.LineOf(part.data());
                declaration.sourceId = sourceId;
                if (declaration.property.empty() || declaration.value.empty()) {
                    report.AddOnce(sourceName, declaration.line, Format("'{}' is left out: the property or the value is empty", UIText::Excerpt(part).c_str()));
                    continue;
                }
                declarations.push_back(std::move(declaration));
            }
            return declarations;
        }

        class SheetReader {
        public:
            /// @p cut: @p text is the head of a sheet the size limit cut, which is reported already
            SheetReader(UICssSheet& sheet, StringView text, uint32_t firstLine, uint32_t sourceId, UIWebReport& report, bool cut)
                : _sheet(sheet), _text(text), _lines(text, firstLine), _sourceId(sourceId), _report(report), _cut(cut) {}

            void ReadRules(size_t begin, size_t end, int media) {
                size_t pos = begin;
                while (pos < end && !_stopped) {
                    while (pos < end && UIWebText::IsSpace(_text[pos])) {
                        ++pos;
                    }
                    if (pos >= end) {
                        return;
                    }
                    if (_text[pos] == '@') {
                        pos = ReadAtRule(pos, end, media);
                        continue;
                    }
                    const size_t open = _text.find('{', pos);
                    if (open == StringView::npos || open >= end) {
                        Report(pos, "a rule without a body is left out");
                        return;
                    }
                    const size_t close = std::min(CloseOfBlock(open, pos), end);
                    ReadRule(_text.substr(pos, open - pos), _text.substr(open + 1, close - open - 1), media);
                    pos = close + 1;
                }
            }

        private:
            /// Reports @p why at @p pos and ends the read of the sheet: what was read stays, the rest is left out
            void Stop(size_t pos, String why) {
                Report(pos, std::move(why));
                _report.broken = true;
                _stopped = true;
            }

            /// FindClosingBrace for the rule or at-rule at @p pos; a block that is never closed is a sheet that is not whole
            size_t CloseOfBlock(size_t open, size_t pos) {
                const size_t close = FindClosingBrace(_text, open);
                if (close == _text.size() && !_cut) {
                    Report(pos, "a '{' is never closed");
                    _report.broken = true;
                }
                return close;
            }

            void Report(size_t pos, String message) {
                _report.AddOnce(_sheet.sources[_sourceId], _lines.LineOf(_text.data() + std::min(pos, _text.size() - 1)), std::move(message));
            }

            size_t ReadAtRule(size_t pos, size_t end, int media) {
                size_t nameEnd = pos + 1;
                while (nameEnd < end && AsciiText::IsNameCharacter(_text[nameEnd])) {
                    ++nameEnd;
                }
                const String name = AsciiText::ToLowerString(_text.substr(pos + 1, nameEnd - pos - 1));
                // One scan for both: a search for each alone runs to the end of the sheet from every at-rule that has none of it
                const size_t open = _text.substr(0, end).find_first_of(";{", nameEnd);
                if (open == StringView::npos || _text[open] == ';') {
                    Report(pos, Format("@{} is not supported", name.c_str()));
                    return open == StringView::npos ? end : open + 1;
                }
                const size_t close = std::min(CloseOfBlock(open, pos), end);
                if (name != "media") {
                    Report(pos, Format("@{} is not supported", name.c_str()));
                } else if (media != -1) {
                    Report(pos, "an @media inside an @media is not supported");
                } else {
                    ReadMedia(pos, _text.substr(nameEnd, open - nameEnd), open, close);
                }
                return close + 1;
            }

            void ReadMedia(size_t pos, StringView prelude, size_t open, size_t close) {
                if (_sheet.medias.size() >= UICssParser::kMaxMediaBlocks) {
                    Report(pos, Format("more than {} @media blocks: this one is left out", UICssParser::kMaxMediaBlocks));
                    return;
                }
                UICssMedia block;
                block.line = _lines.LineOf(_text.data() + pos);
                block.sourceId = _sourceId;
                for (const StringView query : UIWebText::SplitTopLevel(prelude, ',')) {
                    if (block.alternatives.size() >= UICssParser::kMaxMediaAlternatives) {
                        Report(pos, Format("an @media with more than {} queries: the rest are left out", UICssParser::kMaxMediaAlternatives));
                        break;
                    }
                    String why;
                    if (auto condition = ParseMediaQuery(query, why)) {
                        block.alternatives.push_back(*condition);
                    } else {
                        Report(pos, Format("@media query '{}' is left out: {} is not supported", UIText::Excerpt(query).c_str(), why.c_str()));
                    }
                }
                if (block.alternatives.empty()) {
                    return;
                }
                ++_report.mediaBlocks;
                const int index = static_cast<int>(_sheet.medias.size());
                _sheet.medias.push_back(std::move(block));
                ReadRules(open + 1, close, index);
            }

            void ReadRule(StringView prelude, StringView body, int media) {
                const size_t preludePos = static_cast<size_t>(prelude.data() - _text.data());
                if (_sheet.rules.size() >= UICssParser::kMaxRules) {
                    Stop(preludePos, Format("more than {} rules: the rest of the style sheet is left out", UICssParser::kMaxRules));
                    return;
                }
                if (_report.declarations >= UICssParser::kMaxDeclarations) {
                    Stop(preludePos, Format("more than {} declarations: the rest of the style sheet is left out", UICssParser::kMaxDeclarations));
                    return;
                }
                UICssRule rule;
                rule.media = media;
                for (const StringView text : UIWebText::SplitTopLevel(prelude, ',')) {
                    if (rule.selectors.size() >= UICssParser::kMaxSelectorsPerRule) {
                        Report(preludePos, Format("a rule with more than {} selectors: the rest are left out", UICssParser::kMaxSelectorsPerRule));
                        break;
                    }
                    String why;
                    if (auto selector = ParseSelector(text, why)) {
                        rule.selectors.push_back(std::move(*selector));
                    } else {
                        Report(static_cast<size_t>(text.data() - _text.data()), Format("selector '{}' is left out: {} is not supported", UIText::Excerpt(text).c_str(), why.c_str()));
                    }
                }
                if (rule.selectors.empty()) {
                    return;
                }
                rule.declarations = ReadDeclarations(body, _lines, _sourceId, _sheet.sources[_sourceId], _report);
                rule.order = static_cast<uint32_t>(_sheet.rules.size());
                _report.declarations += static_cast<uint32_t>(rule.declarations.size());
                ++_report.rules;
                _sheet.rules.push_back(std::move(rule));
            }

            UICssSheet& _sheet;
            StringView _text;
            LineIndex _lines;
            uint32_t _sourceId;
            UIWebReport& _report;
            bool _cut = false;
            bool _stopped = false;
        };

    }  // namespace

    void UICssParser::ParseInto(UICssSheet& sheet, StringView css, StringView sourceName, uint32_t firstLine, UIWebReport& report) {
        const bool cut = css.size() > kMaxSheetBytes;
        if (cut) {
            report.AddOnce(sourceName, firstLine, Format("the style sheet is longer than {} bytes: the rest is left out", kMaxSheetBytes));
            report.broken = true;
            css = css.substr(0, kMaxSheetBytes);
        }
        Optional<size_t> unclosedComment;
        const String text = StripComments(css, unclosedComment);
        const uint32_t sourceId = static_cast<uint32_t>(sheet.sources.size());
        sheet.sources.push_back(UIText::TidyMessage(sourceName));
        if (unclosedComment && !cut) {
            report.AddOnce(sourceName, LineIndex(text, firstLine).LineOf(text.data() + *unclosedComment), "a comment is never closed");
            report.broken = true;
        }
        SheetReader(sheet, text, firstLine, sourceId, report, cut).ReadRules(0, text.size(), -1);
    }

    Vector<UICssDeclaration> UICssParser::ParseDeclarations(StringView text, uint32_t line, uint32_t sourceId, UIWebReport& report) {
        Optional<size_t> unclosedComment;
        const String stripped = StripComments(text, unclosedComment);
        const LineIndex lines(stripped, line);
        if (unclosedComment) {
            report.AddOnce(kHtmlSource, lines.LineOf(stripped.data() + *unclosedComment), "a comment is never closed");
        }
        return ReadDeclarations(stripped, lines, sourceId, kHtmlSource, report);
    }

}  // namespace BECore
