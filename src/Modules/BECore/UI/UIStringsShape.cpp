#include "UIStringsShape.h"

#include <BECore/UI/UIPlural.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/Widgets/XmlShapeTree.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kStem = "UIStrings";

        constexpr StringView kSaveNote = "the running app keeps the strings it loaded until it starts again";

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
                const bool hasForm = eastl::any_of(EnumUtils<UIPluralCategory>::Values().begin(), EnumUtils<UIPluralCategory>::Values().end(),
                                                   [&](UIPluralCategory category) { return (*strings)[i].FindAttribute(UIPlural::GetName(category)) != nullptr; });
                if (hasForm && (*strings)[i].FindAttribute("text") != nullptr) {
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

    void AddUIStringsShape(XmlShapeRegistry& registry) {
        if (registry.FindByStem(kStem) == nullptr) {
            registry.Register({.stem = kStem, .projectFile = {}, .rootElement = "UIStrings", .shape = &GetUIStringsShape(), .check = CheckUIStrings, .saveNote = kSaveNote});
        }
    }

}  // namespace BECore
