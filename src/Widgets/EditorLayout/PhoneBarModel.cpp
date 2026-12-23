#include "PhoneBarModel.h"

#include <Generated/PhoneBarModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PhonePanelTable.h>

namespace BECore {

    TypedRef PhoneBarModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void PhoneBarModel::Update() {
        IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
        const PhoneLayoutModel* const pages = host != nullptr ? host->GetPhonePages() : nullptr;
        if (pages == nullptr) {
            _view = PhonePagesView{};
            _listed.clear();
            return;
        }
        _panels.clear();
        for (const EditorPanelRegistry::Entry& entry : EditorPanelRegistry::GetInstance().GetEntries()) {
            _panels.push_back(entry.id);
        }
        PhoneLayoutModel::Offer(Span<const PoolString>(_panels.data(), _panels.size()), _offered);
        if (_offered == _listed && pages->GetCurrent() == _listedCurrent) {
            return;
        }
        pages->FillView(_view, Span<const PoolString>(_offered.data(), _offered.size()));
        _listed = _offered;
        _listedCurrent = pages->GetCurrent();
    }

    bool PhoneBarModel::RunCommand(StringView id, StringView argument) {
        if (id != EditorCommandIds::kPhoneOpen.View()) {
            return false;
        }
        IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
        PhoneLayoutModel* const pages = host != nullptr ? host->GetPhonePages() : nullptr;
        if (pages == nullptr) {
            return true;
        }
        // The argument is a file's text, so it is matched against the panels that exist and never interned
        for (const EditorPanelRegistry::Entry& entry : EditorPanelRegistry::GetInstance().GetEntries()) {
            if (entry.id.ToStringView() != argument) {
                continue;
            }
            if (GetPhonePolicy(entry.id) == PhonePolicy::Hidden) {
                return true;
            }
            if (!entry.panel->IsOpen()) {
                entry.panel->SetOpen(true);
            }
            pages->NotifyOpened(entry.id);
            return true;
        }
        return true;
    }

}  // namespace BECore
