#include "AppDocumentPanelsWidget.h"

#include <Generated/AppDocumentPanelsWidget.gen.hpp>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorUndo.h>

namespace BECore {

    bool AppDocumentPanelsWidget::Initialize(IDeserializer& /*deserializer*/) {
        Subscribe<EditorCommandEvent, &AppDocumentPanelsWidget::OnCommand>(this);
        return true;
    }

    void AppDocumentPanelsWidget::Update() {
        IAppDocument* const active = AppDocuments::GetInstance().GetActive();
        if (active != _hosted) {
            Host(active);
        }
        for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
            panel->Update();
        }
    }

    void AppDocumentPanelsWidget::Host(IAppDocument* document) {
        _panels.clear();
        _hosted = document;
        if (document == nullptr) {
            return;
        }
        for (const StringView asset : document->GetPanelAssets()) {
            IntrusivePtr<AssetPanelWidget> panel = New<AssetPanelWidget>();
            panel->SetAsset(asset);
            if (_configs != nullptr) {
                panel->SetConfigManager(*_configs);
            }
            panel->SetHosted([document] {
                // A panel outlives its document's Close by the rest of the frame
                if (AppDocuments::GetInstance().GetActive() == document) {
                    EditorUndoRegistry::GetInstance().Focus(*document);
                }
            });
            panel->Connect();
            panel->SetOpen(true);
            _panels.push_back(std::move(panel));
        }
    }

    void AppDocumentPanelsWidget::OnCommand(const EditorCommandEvent& event) {
        if (event.commandId.ToStringView() != EditorCommandIds::kDocumentShowPanels.View()) {
            return;
        }
        for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
            if (!panel->IsOpen()) {
                panel->SetOpen(true);
            }
        }
    }

}  // namespace BECore
