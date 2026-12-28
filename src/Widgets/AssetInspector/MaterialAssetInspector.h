#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Types/Types.h>
#include <Widgets/AssetInspector/MaterialInspectorView.h>
#include <Widgets/AssetInspector/XmlDocumentAssetInspector.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class MaterialDocument;
    class MaterialPreview;

    /**
     * @brief The window of a material file: a toolbar, the material on a shape or a sprite material on a picture, and the shader, the state and a
     * widget for each parameter and texture, over the one `MaterialDocument` of the `ContentDocuments` that the `doc_*` methods edit
     *
     * A value that a widget drags shows in the loaded resource at once and becomes one step of the document when the item is let go. The rules:
     * `Widgets/AssetInspector/CLAUDE.md`, "The material window".
     */
    class MaterialAssetInspector final : public XmlDocumentAssetInspector {
    public:
        static constexpr auto kId = "materialInspector"_intern;

        explicit MaterialAssetInspector(const AssetInspectorContext& context);
        ~MaterialAssetInspector() override;
        MaterialAssetInspector(const MaterialAssetInspector&) = delete;
        MaterialAssetInspector& operator=(const MaterialAssetInspector&) = delete;

        void Draw() override;
        void OnHidden() override;

        /// The document the window edits; null while the file takes no edit here
        [[nodiscard]] MaterialDocument* GetDocument() const;

        [[nodiscard]] const MaterialInspectorView& GetView() const {
            return _view;
        }

    private:
        /// The controls of the preview and its picture of the material, which write nothing
        void DrawPreview();
        /// The pickers of the shape and of its model
        void DrawShapeControls();
        /// The picker of the picture and the per-sprite values to try
        void DrawSpriteControls();
        /// The widgets of the material in a child that scrolls, so the picture stays in view
        void DrawValues();
        /// The shader, its error and the state the material draws with
        void DrawState();
        /// The parameters of the shader, the names the file sets that the shader lacks apart
        void DrawParameters();
        void DrawParameter(size_t row);
        void DrawTextures();
        void DrawTexture(const MaterialEdits::TextureRow& row);
        /// How a mesh reads the texture of @p item past UV 0 to 1, a combo an axis
        void DrawWraps(const MaterialTexture& item);
        void DrawWrap(const char* label, PoolString texture, StringView field, TextureWrap value);
        /// The names the shader does not have, each with a button that takes it out of the file
        void DrawUnknown();
        /// A pick of a combo or a box is one step of the document
        void Pick(StringView path, const PropertyValue& value);
        /// A combo of the values of the enum @p TEnum, which the material holds at @p path
        template <typename TEnum>
        void DrawEnum(const char* label, StringView path, TEnum value);
        /// Shows the values a widget has changed, with no step yet
        void Hold(size_t row);
        /// Writes what is held once no item is
        void FinishGesture();
        /// Writes what is held as a step, ahead of a pick: the click that picks can be what left a field, with the field's value still held
        void WriteHeld();
        /// The material a pick starts from, the held value in it, which the pick's step then writes
        [[nodiscard]] MaterialAsset TakeAsset();
        /// Takes back what is held: the resource shows the document again
        void DropGesture();
        /// Writes @p asset, made from the view, as one step named by @p path; dropped when the document moved since the view was made
        void Write(MaterialAsset asset, StringView path);
        void TakeBack();
        /// Takes the item of the parameter or texture @p name out of the file
        void ResetParameter(PoolString name);
        void ResetTexture(PoolString name);

        MaterialInspectorView _view;
        UniquePtr<MaterialPreview> _preview;  // null until a frame draws a document
        Optional<MaterialAsset> _held;        // the material with the change a widget makes, until its item is let go
        String _heldPath;                     // what the held change is called in the step
        uint32_t _heldItem = 0;               // the item that makes the held change
        uint32_t _heldBeforeWidgets = 0;      // the active item as the frame's widgets found it
    };

}  // namespace BECore
