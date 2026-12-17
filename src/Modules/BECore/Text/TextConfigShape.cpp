#include "TextConfigShape.h"

#include <BECore/Text/FontAtlas.h>
#include <BECore/Text/TextSettings.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Widgets/XmlShapeTree.h>

namespace BECore {

    namespace {

        constexpr StringView kStem = "TextConfig";

        const XmlShape& FaceShape() {
            static const XmlShape shape{
                .attributes = {
                    {.name = "weight", .kind = XmlAttributeKind::Integer, .required = true, .range = XmlShapeRange{TextSettingsLimits::kMinFaceWeight, TextSettingsLimits::kMaxFaceWeight}},
                    {.name = "path", .required = true},
                }};
            return shape;
        }

        const XmlShape& FamilyShape() {
            static const XmlShape shape{.attributes = {{.name = "name", .required = true}}, .lists = {{.name = "faces", .element = "face", .shape = &FaceShape()}}};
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
                                                   {.name = "pageSize", .kind = XmlAttributeKind::Unsigned, .range = XmlShapeRange{FontAtlas::kMinPageSize, TextSettingsLimits::kMaxPageSize}}},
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
        CheckPreload(root, problems);
        return problems;
    }

    void AddTextConfigShape(XmlShapeRegistry& registry) {
        if (registry.FindByStem(kStem) == nullptr) {
            registry.Register({.stem = kStem, .projectFile = {}, .rootElement = "TextConfig", .shape = &GetTextConfigShape(), .check = CheckTextConfig});
        }
    }

}  // namespace BECore
