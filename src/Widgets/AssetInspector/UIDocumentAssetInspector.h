#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/AssetInspector/UIDocumentPreview.h>

namespace BECore {

    class IRenderTarget;

    /**
     * @brief The window of a UI document: the screen it describes, fitted into the window and never above 100%, landscape or portrait
     *
     * The screen is `UIDocumentPreview`'s and is drawn again in every frame in which the window shows, so it follows the variables, the strings and the
     * theme. It takes no input.
     */
    class UIDocumentAssetInspector final : public IAssetInspector {
    public:
        static constexpr auto kId = "uiDocumentInspector"_intern;

        explicit UIDocumentAssetInspector(const AssetInspectorContext& context);

        void Draw() override;
        void OnFileChanged() override;

        [[nodiscard]] const UIDocumentPreview& GetPreview() const {
            return _preview;
        }

    private:
        static void DrawTarget(const IRenderTarget& target);

        UIDocumentPreview _preview;
    };

}  // namespace BECore
