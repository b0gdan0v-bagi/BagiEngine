#include "MaterialAsset.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Generated/MaterialAsset.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kRootName = "Material";
        constexpr StringView kParametersElement = "parameters";
        constexpr StringView kTexturesElement = "textures";

        String AtLine(String text, int32_t line) {
            return line == 0 ? text : Format("{} (line {})", text, line);
        }

        String DescribeFinding(const DeserializeError& error) {
            return AtLine(error.path.empty() ? error.errorMessage : Format("{}: {}", error.path, error.errorMessage), error.line);
        }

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
        if (!document.LoadFromString(xmlText)) {
            return std::unexpected(Vector<String>{String("the text is not XML")});
        }
        const XmlNode root = document.GetRoot();
        if (root.Name() != kRootName) {
            return std::unexpected(Vector<String>{Format("the root element is '{}', not '{}'", root.Name(), kRootName)});
        }

        MaterialAsset asset;
        XmlDeserializer deserializer;
        deserializer.SetDiagnostics(DiagnosticsMode::Error);
        deserializer.SetStrictValues(true);
        deserializer.SetStrictLayout(true);
        if (!deserializer.LoadFromXmlNode(root, &document.GetLines())) {
            return std::unexpected(Vector<String>{String("the document cannot be read")});
        }
        asset.Deserialize(deserializer);
        deserializer.FinishLoad();

        Vector<String> findings;
        for (const DeserializeError& error : deserializer.GetErrors()) {
            findings.push_back(DescribeFinding(error));
        }
        for (const DeserializeError& warning : deserializer.GetWarnings()) {
            findings.push_back(DescribeFinding(warning));
        }
        CheckItems(document, asset, findings);
        if (!findings.empty()) {
            return std::unexpected(std::move(findings));
        }
        return asset;
    }

}  // namespace BECore
