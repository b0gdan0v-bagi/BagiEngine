#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Types/Types.h>
#include <Widgets/AssetInspector/MaterialInspectorView.h>
#include <Widgets/AssetInspector/XmlDocumentAssetInspector.h>

namespace BECore {

    class MaterialDocument;

    /**
     * @brief The window of a material file: a toolbar, the shader and the state, over the one `MaterialDocument` of the `ContentDocuments` that the
     * `doc_*` methods edit
     *
     * The rules: `Widgets/AssetInspector/CLAUDE.md`, "The material window".
     */
    class MaterialAssetInspector final : public XmlDocumentAssetInspector {
    public:
        static constexpr auto kId = "materialInspector"_intern;

        explicit MaterialAssetInspector(const AssetInspectorContext& context);

        void Draw() override;

        /// The document the window edits; null while the file takes no edit here
        [[nodiscard]] MaterialDocument* GetDocument() const;

        [[nodiscard]] const MaterialInspectorView& GetView() const {
            return _view;
        }

    private:
        /// The shader, its error and the state the material draws with
        void DrawState();
        /// A pick of a combo or a box is one step of the document
        void Pick(StringView path, const PropertyValue& value);
        /// A combo of the values of the enum @p TEnum, which the material holds at @p path
        template <typename TEnum>
        void DrawEnum(const char* label, StringView path, TEnum value);

        MaterialInspectorView _view;
    };

}  // namespace BECore
