#include "TextConfigShape.h"

#include <BECore/Text/FontAtlas.h>
#include <BECore/Text/TextSettings.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Widgets/XmlShapeTree.h>

namespace BECore {

    namespace {

        constexpr StringView kStem = "TextConfig";
        constexpr StringView kNewText = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<TextConfig>\n</TextConfig>\n";

        const XmlShape& FaceShape() {
            static const XmlShape shape{
                .attributes = {
                    {.name = "weight", .kind = XmlAttributeKind::Integer, .required = true, .range = XmlShapeRange{TextSettingsLimits::kMinFaceWeight, TextSettingsLimits::kMaxFaceWeight}},
                    {.name = "path", .required = true},
                }};
            return shape;
        }

        const XmlShape& FamilyShape() {
            static const XmlShape shape{.attributes = {{.name = "name", .required = true}, {.name = "fallback"}, {.name = "baselineShift"}},
                                        .lists = {{.name = "faces", .element = "face", .shape = &FaceShape()}}};
            return shape;
        }

        const XmlShape& RangeShape() {
            static const XmlShape shape{.attributes = {
                                            {.name = "name"},
                                            {.name = "from", .kind = XmlAttributeKind::Unsigned, .required = true, .range = XmlShapeRange{0, Utf8::kMaxCodePoint}},
                                            {.name = "to", .kind = XmlAttributeKind::Unsigned, .required = true, .range = XmlShapeRange{0, Utf8::kMaxCodePoint}},
                                        }};
            return shape;
        }

        [[nodiscard]] bool IsBlank(const String* text) {
            return text == nullptr || text->empty();
        }

        /// The number the attribute holds; null when it is unset (a file's text always parses: the tree refuses one that does not)
        [[nodiscard]] Optional<int64_t> NumberOf(const XmlShapeElement& element, StringView name) {
            const String* text = element.FindAttribute(name);
            return text != nullptr ? StringUtils::ParseNumber<int64_t>(StringView(*text)) : std::nullopt;
        }

        void CheckFamilies(const XmlShapeElement& root, Vector<String>& problems) {
            const Vector<XmlShapeElement>* families = root.FindList("families");
            if (families == nullptr) {
                return;
            }
            for (size_t i = 0; i < families->size(); ++i) {
                const XmlShapeElement& family = (*families)[i];
                const String* name = family.FindAttribute("name");
                if (IsBlank(name)) {
                    problems.push_back(Format("families[{}]: a family needs a name", i));
                } else {
                    for (size_t before = 0; before < i; ++before) {
                        const String* other = (*families)[before].FindAttribute("name");
                        if (other != nullptr && *other == *name) {
                            problems.push_back(Format("families[{}]: the name '{}' is taken by families[{}]", i, *name, before));
                            break;
                        }
                    }
                }
                const Vector<XmlShapeElement>* faces = family.FindList("faces");
                if (faces == nullptr || faces->empty()) {
                    problems.push_back(Format("families[{}]: a family needs a face", i));
                    continue;
                }
                for (size_t f = 0; f < faces->size(); ++f) {
                    const XmlShapeElement& face = (*faces)[f];
                    const Optional<int64_t> weight = NumberOf(face, "weight");
                    if (!weight || *weight < TextSettingsLimits::kMinFaceWeight || *weight > TextSettingsLimits::kMaxFaceWeight) {
                        problems.push_back(Format("families[{}].faces[{}]: a face needs a weight of {} to {}", i, f, TextSettingsLimits::kMinFaceWeight, TextSettingsLimits::kMaxFaceWeight));
                    }
                    if (IsBlank(face.FindAttribute("path"))) {
                        problems.push_back(Format("families[{}].faces[{}]: a face needs a path", i, f));
                    }
                }
            }
        }

        [[nodiscard]] Vector<StringView> FamilyListOf(const XmlShapeElement& element) {
            Vector<StringView> names;
            if (const String* list = element.FindAttribute("fallback")) {
                for (const StringView name : SplitFamilyList(StringView(*list))) {
                    names.push_back(name);
                }
            }
            return names;
        }

        void AddOnce(Vector<StringView>& names, StringView name) {
            if (eastl::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(name);
            }
        }

        /// Every name of a `fallback` is a family of the table, and no chain that TextSettings::ResolveFontChain makes loses a font for lack of room
        void CheckFallbacks(const XmlShapeElement& root, Vector<String>& problems) {
            const Vector<XmlShapeElement>* families = root.FindList("families");
            Vector<StringView> table;
            for (size_t i = 0; families != nullptr && i < families->size(); ++i) {
                if (const String* name = (*families)[i].FindAttribute("name")) {
                    table.push_back(StringView(*name));
                }
            }
            const auto checkNames = [&table, &problems](const Vector<StringView>& names, StringView where) {
                for (const StringView name : names) {
                    if (eastl::find(table.begin(), table.end(), name) == table.end()) {
                        problems.push_back(Format("{}fallback: '{}' is no family of the table", where, name));
                    }
                }
            };

            const Vector<StringView> everyText = FamilyListOf(root);
            checkNames(everyText, "");
            // A text of a `fontPath`: the path, then the root fallbacks
            Vector<StringView> ofPath;
            for (const StringView name : everyText) {
                AddOnce(ofPath, name);
            }
            if (ofPath.size() + 1 > FontChain::kMaxFonts) {
                problems.push_back(Format("fallback: a chain of a font path holds {} fonts, at most {}", ofPath.size() + 1, FontChain::kMaxFonts));
            }

            for (size_t i = 0; families != nullptr && i < families->size(); ++i) {
                const XmlShapeElement& family = (*families)[i];
                if (const String* shift = family.FindAttribute("baselineShift"); shift && !StringUtils::ParseNumber<float>(StringView(*shift))) {
                    problems.push_back(Format("families[{}]: baselineShift '{}' is not a number", i, *shift));
                }
                const String* name = family.FindAttribute("name");
                if (IsBlank(name)) {
                    continue;
                }
                const Vector<StringView> own = FamilyListOf(family);
                checkNames(own, Format("families[{}].", i));
                Vector<StringView> chain{StringView(*name)};
                for (const StringView other : own) {
                    AddOnce(chain, other);
                }
                for (const StringView other : everyText) {
                    AddOnce(chain, other);
                }
                if (chain.size() > FontChain::kMaxFonts) {
                    problems.push_back(Format("families[{}]: its chain holds {} fonts, at most {}", i, chain.size(), FontChain::kMaxFonts));
                }
            }
        }

        void CheckPreload(const XmlShapeElement& root, Vector<String>& problems) {
            const Vector<XmlShapeElement>* ranges = root.FindList("preload");
            if (ranges == nullptr) {
                return;
            }
            for (size_t i = 0; i < ranges->size(); ++i) {
                const Optional<int64_t> from = NumberOf((*ranges)[i], "from");
                const Optional<int64_t> to = NumberOf((*ranges)[i], "to");
                if (!from || !to) {
                    problems.push_back(Format("preload[{}]: a range needs from and to", i));
                } else if (*from > *to) {
                    problems.push_back(Format("preload[{}]: from {} is past to {}", i, *from, *to));
                } else if (*to > static_cast<int64_t>(Utf8::kMaxCodePoint)) {
                    problems.push_back(Format("preload[{}]: to {} is past the last code point {}", i, *to, static_cast<uint32_t>(Utf8::kMaxCodePoint)));
                }
            }
        }

    }  // namespace

    const XmlShape& GetTextConfigShape() {
        static const XmlShape shape{.attributes = {{.name = "defaultFont"},
                                                   {.name = "defaultFamily"},
                                                   {.name = "pageSize", .kind = XmlAttributeKind::Unsigned, .range = XmlShapeRange{FontAtlas::kMinPageSize, TextSettingsLimits::kMaxPageSize}},
                                                   {.name = "fallback"}},
                                    .lists = {{.name = "families", .element = "family", .wrapper = "families", .shape = &FamilyShape()},
                                              {.name = "preload", .element = "range", .wrapper = "preload", .shape = &RangeShape()}}};
        return shape;
    }

    Vector<String> CheckTextConfig(const XmlShapeElement& root) {
        Vector<String> problems;
        if (const Optional<int64_t> pageSize = NumberOf(root, "pageSize");
            pageSize && (*pageSize < static_cast<int64_t>(FontAtlas::kMinPageSize) || *pageSize > static_cast<int64_t>(TextSettingsLimits::kMaxPageSize))) {
            problems.push_back(Format("pageSize: {} is outside {} to {}", *pageSize, FontAtlas::kMinPageSize, TextSettingsLimits::kMaxPageSize));
        }
        CheckFamilies(root, problems);
        CheckFallbacks(root, problems);
        CheckPreload(root, problems);
        return problems;
    }

    void AddTextConfigShape(XmlShapeRegistry& registry) {
        if (registry.FindByStem(kStem) == nullptr) {
            registry.Register({.stem = kStem, .projectFile = {}, .rootElement = "TextConfig", .shape = &GetTextConfigShape(), .check = CheckTextConfig, .newText = kNewText});
        }
    }

}  // namespace BECore
