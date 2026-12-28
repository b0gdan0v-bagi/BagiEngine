#include "MaterialAsset.h"

#include <BECore/Reflection/StrictDocument.h>
#include <Generated/MaterialAsset.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kRootName = "Material";
        constexpr StringView kParametersElement = "parameters";
        constexpr StringView kTexturesElement = "textures";

        /// Calls @p check with each item of @p items and the line of its element in the list @p list
        template <typename TItem, typename TCheck>
        void ForEachWithLine(const XmlDocument& document, StringView list, const Vector<TItem>& items, TCheck&& check) {
            size_t index = 0;
            for (const XmlNode node : document.GetRoot().GetChild(list).Children()) {
                if (index >= items.size()) {
                    break;
                }
                check(index, items[index], document.GetLines().LineOf(node.GetPugiNode()));
                ++index;
            }
        }

        /// The rule every list shares: each item has a name, and no two the same
        template <typename TItem>
        void CheckName(StringView list, const Vector<TItem>& items, size_t index, int32_t line, Vector<String>& findings) {
            const PoolString name = items[index].name;
            if (name.Empty()) {
                findings.push_back(AtLine(Format("{}[{}]: has no name", list, index), line));
            } else if (std::ranges::find(items.begin(), items.begin() + index, name, &TItem::name) != items.begin() + index) {
                findings.push_back(AtLine(Format("{}[{}]: '{}' is listed twice", list, index, name.ToStringView()), line));
            }
        }

        void CheckItems(const XmlDocument& document, const MaterialAsset& asset, Vector<String>& findings) {
            ForEachWithLine(document, kParametersElement, asset.parameters,
                            [&](size_t index, const MaterialParameter&, int32_t line) { CheckName(kParametersElement, asset.parameters, index, line, findings); });
            ForEachWithLine(document, kTexturesElement, asset.textures, [&](size_t index, const MaterialTexture& texture, int32_t line) {
                CheckName(kTexturesElement, asset.textures, index, line, findings);
                if (texture.texturePath.Empty() && texture.spriteId.Empty()) {
                    findings.push_back(AtLine(Format("{}[{}]: '{}' has neither texturePath nor spriteId", kTexturesElement, index, texture.name.ToStringView()), line));
                }
            });
        }

    }  // namespace

    std::expected<MaterialAsset, Vector<String>> ReadMaterialAsset(StringView xmlText) {
        XmlDocument document;
        MaterialAsset asset;
        Vector<String> findings;
        if (!ReadStrictDocument(document, xmlText, kRootName, asset, findings)) {
            return std::unexpected(std::move(findings));
        }
        CheckItems(document, asset, findings);
        if (!findings.empty()) {
            return std::unexpected(std::move(findings));
        }
        return asset;
    }

}  // namespace BECore
