#include "UIStringGlyphs.h"

#include <BECore/Text/TextCoverage.h>
#include <BECore/Text/Utf8.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxListedCodePoints = 5;

    }  // namespace

    Optional<String> FindUIStringGlyphProblem(const TextCoverage& coverage, StringView language, StringView key, StringView text, Optional<UIPluralCategory> form) {
        const auto subject = [language, key, form] {
            String name = "{}: the string '{}'"_format(language, key);
            if (form) {
                name += " [{}]"_format(UIPlural::GetName(*form));
            }
            return name;
        };

        // The missing characters of one chain only, so that the message is true of every one it lists
        Optional<PoolString> lacking;
        Vector<char32_t> missing;
        size_t pos = 0;
        while (pos < text.size()) {
            const char32_t codePoint = Utf8::DecodeNext(text, pos);
            if (codePoint == U'\n' || codePoint == U'\r' || codePoint == U'\t') {
                continue;
            }
            if (const StringView script = FindShapingScript(codePoint); !script.empty()) {
                return "{} holds {} (U+{:04X}), which needs shaping that the engine does not do"_format(subject(), script, static_cast<uint32_t>(codePoint));
            }
            const Optional<PoolString> family = coverage.FindLackingChain(codePoint);
            if (family && (!lacking || *lacking == *family) && missing.size() < kMaxListedCodePoints && eastl::find(missing.begin(), missing.end(), codePoint) == missing.end()) {
                lacking = family;
                missing.push_back(codePoint);
            }
        }
        if (!lacking) {
            return std::nullopt;
        }

        String listed;
        for (const char32_t codePoint : missing) {
            if (!listed.empty()) {
                listed += ", ";
            }
            listed += "U+{:04X}"_format(static_cast<uint32_t>(codePoint));
        }
        const String fonts = lacking->Empty() ? String{"the default font"} : "the family '{}'"_format(lacking->ToStringView());
        return "{} holds {}, which the fonts of {} lack"_format(subject(), listed, fonts);
    }

}  // namespace BECore
