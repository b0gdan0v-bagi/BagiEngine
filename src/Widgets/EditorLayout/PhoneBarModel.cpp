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
        const PhoneLayoutModel* const pages = EditorLayoutHostRegistry::GetInstance().Get() != nullptr ? EditorLayoutHostRegistry::GetInstance().Get()->GetPhonePages() : nullptr;
        if (pages == nullptr) {
            _view = PhonePagesView{};
            return;
        }
        Vector<PoolString> panels;
        for (const EditorPanelRegistry::Entry& entry : EditorPanelRegistry::GetInstance().GetEntries()) {
            panels.push_back(entry.id);
        }
        pages->FillView(_view, Span<const PoolString>(panels.data(), panels.size()));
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
