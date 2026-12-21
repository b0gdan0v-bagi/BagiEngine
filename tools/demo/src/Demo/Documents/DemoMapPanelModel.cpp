#include "DemoMapPanelModel.h"

#if BE_WITH_EDITOR

#include <Demo/Documents/DemoMapDocument.h>
#include <Generated/DemoMapPanelModel.gen.hpp>
#include <Widgets/AppDocuments/AppDocuments.h>

namespace BECore::Demo {

    TypedRef DemoMapPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void DemoMapPanelModel::Update() {
        // The document may be closed for a frame before its panels are taken down
        const DemoMapDocument* const document = AppDocuments::GetInstance().Find<DemoMapDocument>();
        const uint64_t revision = document != nullptr ? document->GetRevision() : 0;
        if (revision == _builtRevision) {
            return;
        }
        _builtRevision = revision;
        _view = {};
        if (document == nullptr || document->GetDocumentName().empty()) {
            return;
        }
        _view.open = true;
        _view.title = String(document->GetDocumentName());
        if (document->IsDirty()) {
            _view.title += " (unsaved)";
        }
        _view.rows = FormatDemoMap(document->GetMap());
        // Without the last line end, which would draw an empty line
        _view.rows.pop_back();
        _view.brush = Format("Brush: {}", document->GetBrushName());
    }

}  // namespace BECore::Demo

#endif  // BE_WITH_EDITOR
