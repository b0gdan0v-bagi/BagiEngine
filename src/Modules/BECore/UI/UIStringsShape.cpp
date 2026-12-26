#include "UIStringsShape.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Text/TextCoverage.h>
#include <BECore/UI/UIPlural.h>
#include <BECore/UI/UIStringGaps.h>
#include <BECore/UI/UIStringGlyphs.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/Widgets/XmlShapeTree.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kStem = "UIStrings";

        constexpr StringView kSaveNote = "the running app keeps the strings it loaded until it starts again";

        // A table with no language takes no string
        constexpr StringView kNewText = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<UIStrings default=\"en\">\n    <language id=\"en\">\n    </language>\n</UIStrings>\n";

        const XmlShape& StringShape() {
            static const XmlShape shape = [] {
                XmlShape string{.attributes = {{.name = "key", .required = true}, {.name = "text"}}};
                for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                    string.attributes.push_back({.name = UIPlural::GetName(category)});
                }
                return string;
            }();
            return shape;
        }

        const XmlShape& LanguageShape() {
            static const XmlShape shape{.attributes = {{.name = "id", .required = true}}, .lists = {{.name = "strings", .element = "string", .shape = &StringShape()}}};
            return shape;
        }

        UIPlural::Categories FormsOf(const XmlShapeElement& string) {
            UIPlural::Categories forms = 0;
            for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                if (string.FindAttribute(UIPlural::GetName(category)) != nullptr) {
                    forms |= UIPlural::Bit(category);
                }
            }
            return forms;
        }

        void CheckStrings(const XmlShapeElement& language, size_t index, Vector<String>& problems) {
            const Vector<XmlShapeElement>* strings = language.FindList("strings");
            if (strings == nullptr) {
                return;
            }
            for (size_t i = 0; i < strings->size(); ++i) {
                const String* key = (*strings)[i].FindAttribute("key");
                if (key == nullptr || !UIStrings::IsValidKey(StringView(*key))) {
                    problems.push_back(Format("languages[{}].strings[{}]: the key is empty or holds '}}' or '|'", index, i));
                    continue;
                }
                if (FormsOf((*strings)[i]) != 0 && (*strings)[i].FindAttribute("text") != nullptr) {
                    problems.push_back(Format("languages[{}].strings[{}]: the key '{}' has both a text and forms", index, i, *key));
                }
                for (size_t before = 0; before < i; ++before) {
                    const String* other = (*strings)[before].FindAttribute("key");
                    if (other != nullptr && *other == *key) {
                        problems.push_back(Format("languages[{}].strings[{}]: the key '{}' is set twice in the language, the first is read", index, i, *key));
                        break;
                    }
                }
            }
        }

        /// The problems of every text and plural form with the fonts the app draws with (FindUIStringGlyphProblem)
        void CheckGlyphs(const XmlShapeElement& root, Vector<String>& problems) {
            const Vector<XmlShapeElement>* languages = root.FindList("languages");
            if (languages == nullptr) {
                return;
            }
            const TextCoverage coverage(CoreManager::GetFontAtlasLibrary().GetSettings());
            for (size_t i = 0; i < languages->size(); ++i) {
                const String* id = (*languages)[i].FindAttribute("id");
                const Vector<XmlShapeElement>* strings = (*languages)[i].FindList("strings");
                if (id == nullptr || strings == nullptr) {
                    continue;
                }
                for (size_t j = 0; j < strings->size(); ++j) {
                    const XmlShapeElement& string = (*strings)[j];
                    const String* key = string.FindAttribute("key");
                    if (key == nullptr) {
                        continue;
                    }
                    const auto check = [&](StringView attribute, Optional<UIPluralCategory> form) {
                        const String* text = string.FindAttribute(attribute);
                        if (text == nullptr) {
                            return;
                        }
                        if (const Optional<String> problem = FindUIStringGlyphProblem(coverage, *id, *key, *text, form)) {
                            problems.push_back(Format("languages[{}].strings[{}]: {}", i, j, *problem));
                        }
                    };
                    check("text", std::nullopt);
                    for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                        check(UIPlural::GetName(category), category);
                    }
                }
            }
        }

        Vector<String> CheckForSave(const XmlShapeElement& root) {
            Vector<String> problems = CheckUIStrings(root);
            CheckGlyphs(root, problems);
            return problems;
        }

    }  // namespace

    const XmlShape& GetUIStringsShape() {
        static const XmlShape shape{.attributes = {{.name = "default"}}, .lists = {{.name = "languages", .element = "language", .shape = &LanguageShape()}}};
        return shape;
    }

    Vector<String> CheckUIStrings(const XmlShapeElement& root) {
        Vector<String> problems;
        const Vector<XmlShapeElement>* languages = root.FindList("languages");
        if (languages == nullptr) {
            return problems;
        }
        bool defaultFound = false;
        const String* defaultId = root.FindAttribute("default");
        for (size_t i = 0; i < languages->size(); ++i) {
            const String* id = (*languages)[i].FindAttribute("id");
            if (id == nullptr || id->empty()) {
                problems.push_back(Format("languages[{}]: a language needs an id", i));
            } else {
                for (size_t before = 0; before < i; ++before) {
                    const String* other = (*languages)[before].FindAttribute("id");
                    if (other != nullptr && *other == *id) {
                        problems.push_back(Format("languages[{}]: the id '{}' is taken by languages[{}]", i, *id, before));
                        break;
                    }
                }
                defaultFound = defaultFound || (defaultId != nullptr && *defaultId == *id);
            }
            CheckStrings((*languages)[i], i, problems);
        }
        if (defaultId != nullptr && !defaultId->empty() && !defaultFound) {
            problems.push_back(Format("default: '{}' names no language", *defaultId));
        }
        return problems;
    }

    Vector<XmlShapeWarning> FindUIStringsShapeGaps(const XmlShapeElement& root) {
        Vector<XmlShapeWarning> warnings;
        const Vector<XmlShapeElement>* list = root.FindList("languages");
        if (list == nullptr) {
            return warnings;
        }
        // A language is listed once a string of it reads, as UIStrings makes its table
        Vector<StringView> languages;
        Vector<String> languagePlaces;
        Vector<UIStringGapSource> strings;
        Vector<String> stringPlaces;
        for (size_t i = 0; i < list->size(); ++i) {
            const String* id = (*list)[i].FindAttribute("id");
            const Vector<XmlShapeElement>* entries = (*list)[i].FindList("strings");
            if (id == nullptr || id->empty() || entries == nullptr) {
                continue;
            }
            for (size_t j = 0; j < entries->size(); ++j) {
                const XmlShapeElement& entry = (*entries)[j];
                const String* key = entry.FindAttribute("key");
                const bool hasText = entry.FindAttribute("text") != nullptr;
                const UIPlural::Categories forms = FormsOf(entry);
                if (key == nullptr || !UIStrings::IsValidKey(StringView(*key)) || (!hasText && forms == 0)) {
                    continue;
                }
                const auto known = eastl::find(languages.begin(), languages.end(), StringView(*id));
                const size_t language = static_cast<size_t>(known - languages.begin());
                if (known == languages.end()) {
                    languages.push_back(StringView(*id));
                    languagePlaces.push_back(Format("languages[{}]", i));
                }
                strings.push_back({language, StringView(*key), hasText, forms});
                stringPlaces.push_back(Format("languages[{}].strings[{}]", i, j));
            }
        }
        for (UIStringGap& gap : FindUIStringGaps(languages, strings)) {
            warnings.push_back({gap.source ? stringPlaces[*gap.source] : languagePlaces[gap.language], eastl::move(gap.message)});
        }
        return warnings;
    }

    void AddUIStringsShape(XmlShapeRegistry& registry) {
        if (registry.FindByStem(kStem) == nullptr) {
            registry.Register({.stem = kStem,
                               .projectFile = {},
                               .rootElement = "UIStrings",
                               .shape = &GetUIStringsShape(),
                               .check = CheckForSave,
                               .saveNote = kSaveNote,
                               .warnings = FindUIStringsShapeGaps,
                               .newText = kNewText});
        }
    }

}  // namespace BECore
