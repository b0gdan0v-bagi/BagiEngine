#include "AppDocumentPanelsWidget.h"

#include <Generated/AppDocumentPanelsWidget.gen.hpp>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>

namespace BECore {

    namespace {

        /// The Phone pages to arrange around the tool of @p document; null for a document without one, and where there are no pages
        PhoneLayoutModel* PagesAroundTool(IAppDocument& document) {
            IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
            return host != nullptr && document.GetViewportTool() != nullptr ? host->GetPhonePages() : nullptr;
        }

        /// The column @p panel stands in, where opening it closes another; nothing elsewhere and with no layout widget
        Optional<PanelPlace> ColumnOf(const AssetPanelWidget& panel) {
            const IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
            const PanelAsset* const asset = panel.GetHolder().Current().Get();
            return host != nullptr && asset != nullptr ? host->FindPanelColumn(PoolString::Intern(StringView(asset->id))) : std::nullopt;
        }

        /// Keeps @p panel from taking the Viewport away from the tool. A docked one is told to the pages at once, or the next `SetOpenPanels` would find it new and turn
        /// to it; a floating one would cover the whole page of a paged layout
        void KeepOffTheViewport(AssetPanelWidget& panel, PhoneLayoutModel& pages) {
            const PanelAsset* const asset = panel.GetHolder().Current().Get();
            if (asset == nullptr) {
                return;
            }
            if (asset->window == PanelWindowKind::Docked) {
                pages.NotifyOpened(PoolString::Intern(StringView(asset->id)));
            } else if (asset->window == PanelWindowKind::Floating && IsPagedLayout(GetActiveEditorLayout())) {
                panel.SetOpen(false);
            }
        }

    }  // namespace

    Vector<PoolString> FindDocumentPanelIds(const ConfigManager& configs) {
        AppDocuments& documents = AppDocuments::GetInstance();
        documents.Discover();
        Vector<PoolString> ids;
        for (const IntrusivePtr<IAppDocument>& document : documents.GetDocuments()) {
            for (const StringView name : document->GetPanelAssets()) {
                // With no predicate the names of commands and models are not checked: the panel does that when it is made
                PanelAssetHolder holder;
                holder.Load(configs, name, {});
                const PanelAsset* const asset = holder.Current().Get();
                if (asset != nullptr && (asset->window == PanelWindowKind::Docked || asset->window == PanelWindowKind::Floating)) {
                    ids.push_back(PoolString::Intern(StringView(asset->id)));
                }
            }
        }
        return ids;
    }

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
        PhoneLayoutModel* const pages = PagesAroundTool(*document);
        const IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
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
            const PanelAsset* const read = panel->GetHolder().Current().Get();
            const Optional<bool> placed = host != nullptr && read != nullptr ? host->FindPlacedPanelOpen(PoolString::Intern(StringView(read->id))) : std::nullopt;
            if (placed) {
                // Or the next note of the flags would take this panel for one of no workspace, and the user's close would be lost with the document
                panel->SetKeptByWorkspaces();
            }
            panel->SetOpen(placed.value_or(true));
            if (pages != nullptr) {
                KeepOffTheViewport(*panel, *pages);
            }
            _panels.push_back(std::move(panel));
        }
        if (pages != nullptr) {
            pages->Open(EditorPanelIds::kViewport);
        }
    }

    void AppDocumentPanelsWidget::OnCommand(const EditorCommandEvent& event) {
        if (event.commandId.ToStringView() != EditorCommandIds::kDocumentShowPanels.View()) {
            return;
        }
        // Opening a second panel of a column would close the one that stands there
        Vector<PanelPlace> taken;
        for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
            if (const Optional<PanelPlace> column = panel->IsOpen() ? ColumnOf(*panel) : std::nullopt) {
                taken.push_back(*column);
            }
        }
        for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
            if (panel->IsOpen()) {
                continue;
            }
            if (const Optional<PanelPlace> column = ColumnOf(*panel)) {
                if (eastl::find(taken.begin(), taken.end(), *column) != taken.end()) {
                    continue;
                }
                taken.push_back(*column);
            }
            panel->SetOpen(true);
        }
    }

}  // namespace BECore
