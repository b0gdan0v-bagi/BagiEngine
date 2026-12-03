#include "HistoryPanelModel.h"

#include <BECore/Edit/CommandHistory.h>
#include <Generated/HistoryPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>

namespace BECore {

    namespace {

        constexpr StringView kStartLabel = "Before the oldest step";
        constexpr StringView kCurrentMark = "Current";
        constexpr StringView kUndoneMark = "Undone";

        void Assign(String& out, StringView text) {
            out.assign(text.data(), text.size());
        }

    }  // namespace

    TypedRef HistoryPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void HistoryPanelModel::Update() {
        const EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        const IUndoTarget& target = registry.GetTarget();
        if (registry.Revision() != _builtTarget || target.GetHistory().Version() != _builtVersion || target.TakesSteps() != _builtTakesSteps ||
            target.GetDocumentName() != StringView(_builtDocument)) {
            RebuildView(target);
            _builtTarget = registry.Revision();
        }
    }

    bool HistoryPanelModel::RunCommand(StringView id, StringView argument) {
        if (id != EditorCommandIds::kHistoryJump.View()) {
            return false;
        }
        if (const Optional<size_t> position = StringUtils::ParseNumber<size_t>(argument)) {
            EditorUndoRegistry::GetInstance().GetTarget().JumpTo(*position);
        }
        return true;
    }

    void HistoryPanelModel::RebuildView(const IUndoTarget& target) {
        const CommandHistory& steps = target.GetHistory();
        _builtVersion = steps.Version();
        _builtTakesSteps = target.TakesSteps();
        Assign(_builtDocument, target.GetDocumentName());

        _view.hasDocument = !_builtDocument.empty();
        _view.document.clear();
        if (_view.hasDocument) {
            AppendFormat(_view.document, "Steps of {}", _builtDocument);
        }
        const size_t count = steps.GetStepCount();
        _view.hasRows = count > 0;
        _view.rows.resize(count > 0 ? count + 1 : 0);
        for (size_t position = 0; position < _view.rows.size(); ++position) {
            HistoryRow& row = _view.rows[position];
            const bool isCurrent = position == steps.GetPosition();
            const bool isUndone = position > steps.GetPosition();
            Assign(row.label, position == 0 ? kStartLabel : steps.GetLabel(position - 1));
            Assign(row.mark, isCurrent ? kCurrentMark : (isUndone ? kUndoneMark : StringView{}));
            row.position.clear();
            AppendFormat(row.position, "{}", position);
            row.canJump = !isCurrent && _builtTakesSteps;
            row.style = isUndone ? PanelTextStyle::Disabled : PanelTextStyle::Normal;
        }
    }

}  // namespace BECore
