#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/IWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>

namespace BECore {

    class ConfigManager;
    class IAppDocument;

    /// The ids of the docked and floating panel assets the document kinds name, read from @p configs: what a workspace can place although the panels exist only
    /// while a document is open. Discovers the kinds
    [[nodiscard]] Vector<PoolString> FindDocumentPanelIds(const ConfigManager& configs);

    /**
     * @brief Hosts an `AssetPanelWidget` per panel asset of the open document (`<widget type="AppDocumentPanelsWidget"/>`)
     *
     * The panels are made and destroyed only at the start of `Update`, so a button of a document's panel may close its document: the widget that is
     * running lives to the end of its frame. A panel opens with its document, unless a workspace places it (`IEditorLayoutHost::FindPlacedPanelOpen`),
     * `document.showPanels` opens the closed ones again (in a column that holds one panel at a time only where none of the document's stands), and the focus
     * arriving at one makes the document the undo target. Listed after `EditorLayoutWidget`,
     * whose dock space the windows dock into. A document with a viewport tool opens on the Viewport page of the Phone layout, its floating panels closed there.
     */
    class AppDocumentPanelsWidget : public IWidget {
        BE_CLASS(AppDocumentPanelsWidget)
    public:
        AppDocumentPanelsWidget() = default;
        ~AppDocumentPanelsWidget() override = default;

        bool Initialize(IDeserializer& deserializer) override;
        void Update() override;
        void Draw() override {}

        /// The config manager the panel assets are read from; the one of `CoreManager` unless a test sets another. It must outlive the widget
        void SetConfigManager(const ConfigManager& configs) {
            _configs = &configs;
        }

        [[nodiscard]] Span<const IntrusivePtr<AssetPanelWidget>> GetPanels() const {
            return {_panels.data(), _panels.size()};
        }

    private:
        void Host(IAppDocument* document);
        void OnCommand(const EditorCommandEvent& event);

        const ConfigManager* _configs = nullptr;
        /// The document the panels are of; compared only, never read through
        const IAppDocument* _hosted = nullptr;
        Vector<IntrusivePtr<AssetPanelWidget>> _panels;
    };

}  // namespace BECore
