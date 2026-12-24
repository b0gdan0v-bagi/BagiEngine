#include "UIStringGaps.h"

#include <BECore/UI/UITidyMessage.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        String CategoryNames(UIPlural::Categories categories) {
            String names;
            for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                if ((categories & UIPlural::Bit(category)) == 0) {
                    continue;
                }
                if (!names.empty()) {
                    names += ", ";
                }
                const StringView name = UIPlural::GetName(category);
                names.append(name.data(), name.size());
            }
            return names;
        }

    }  // namespace

    Vector<UIStringGap> FindUIStringGaps(Span<const StringView> languages, Span<const UIStringGapSource> strings) {
        Vector<size_t> byKey;
        byKey.reserve(strings.size());
        for (size_t i = 0; i < strings.size(); ++i) {
            if (strings[i].hasText || strings[i].forms != 0) {
                byKey.push_back(i);
            }
        }
        eastl::sort(byKey.begin(), byKey.end(), [&](size_t left, size_t right) {
            const UIStringGapSource& a = strings[left];
            const UIStringGapSource& b = strings[right];
            if (a.key != b.key) {
                return a.key < b.key;
            }
            return a.language != b.language ? a.language < b.language : left < right;
        });

        Vector<Optional<UIPluralRule>> rules;
        rules.reserve(languages.size());
        for (const StringView language : languages) {
            rules.push_back(UIPlural::FindRule(language));
        }

        Vector<UIStringGap> gaps;
        const auto add = [&](UIStringGapKind kind, size_t language, Optional<size_t> source, StringView key, const String& what) {
            const String message = Format("{}: {}", UIText::Excerpt(languages[language]), what);
            gaps.push_back({kind, language, source, String(key.data(), key.size()), UIText::TidyMessage(StringView(message))});
        };

        bool tableHasForms = false;
        for (size_t begin = 0; begin < byKey.size();) {
            const StringView key = strings[byKey[begin]].key;
            bool hasForms = false;
            size_t end = begin;
            for (; end < byKey.size() && strings[byKey[end]].key == key; ++end) {
                hasForms = hasForms || strings[byKey[end]].forms != 0;
            }
            tableHasForms = tableHasForms || hasForms;

            size_t next = begin;
            for (size_t language = 0; language < languages.size(); ++language) {
                if (next == end || strings[byKey[next]].language != language) {
                    add(UIStringGapKind::MissingKey, language, std::nullopt, key, Format("the string '{}' is missing", UIText::Excerpt(key)));
                    continue;
                }
                const size_t source = byKey[next];
                while (next < end && strings[byKey[next]].language == language) {
                    ++next;
                }
                if (!hasForms || !rules[language]) {
                    continue;
                }
                const UIPlural::Categories has = strings[source].forms != 0 ? strings[source].forms : UIPlural::Bit(UIPluralCategory::Other);
                const auto lacking = static_cast<UIPlural::Categories>(UIPlural::GetCategories(*rules[language]) & ~has);
                if (lacking != 0) {
                    add(UIStringGapKind::MissingForms, language, source, key, Format("the string '{}' lacks {}", UIText::Excerpt(key), CategoryNames(lacking)));
                }
            }
            begin = end;
        }

        if (tableHasForms) {
            for (size_t language = 0; language < languages.size(); ++language) {
                if (!rules[language]) {
                    add(UIStringGapKind::UnknownRules, language, std::nullopt, {}, "the plural rules of the language are unknown, and the table has forms");
                }
            }
        }

        // The empty key of UnknownRules puts it first in its language
        eastl::sort(gaps.begin(), gaps.end(), [](const UIStringGap& a, const UIStringGap& b) { return a.language != b.language ? a.language < b.language : a.key < b.key; });
        return gaps;
    }

}  // namespace BECore
