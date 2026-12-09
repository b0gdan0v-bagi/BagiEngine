#include "DocumentUndoControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Scene/SceneControlUndoAnswers.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentUndoAnswers.h>
#include <BECore/Widgets/EditorDocuments.h>

namespace BECore {

    namespace {

        /// The document of @p id and its history, which the document has refreshed as every operation of it does
        struct OpenHistory {
            ContentDocument* document = nullptr;
            CommandHistory* history = nullptr;
        };

        std::expected<OpenHistory, ControlError> RequireHistory(DocumentUndoSources& sources, StringView id) {
            if (const auto runs = RequireEditorRuns(sources.editorRuns); !runs) {
                return std::unexpected(runs.error());
            }
            if (sources.documents == nullptr || sources.panels == nullptr) {
                return std::unexpected(MakeControlError(ContentDocumentErrors::kUnknownDocument, Format("no document '{}' is open", ShownClientText(id))));
            }
            const std::expected<ContentDocument*, ControlError> document = RequireOpenDocument(*sources.documents, *sources.panels, id);
            if (!document) {
                return std::unexpected(document.error());
            }
            const std::expected<CommandHistory*, ControlError> history = (*document)->GetHistory();
            if (!history) {
                return std::unexpected(history.error());
            }
            if (*history == nullptr) {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("the document '{}' keeps no history of its edits", ShownClientText(id))));
            }
            return OpenHistory{*document, *history};
        }

    }  // namespace

    std::expected<Optional<String>, ControlError> ReadDocumentParam(JsonView params) {
        if (!FindParam(params, "document")) {
            return Optional<String>{};
        }
        std::expected<String, ControlError> id = RequireParamString(params, "document");
        if (!id) {
            return std::unexpected(std::move(id.error()));
        }
        return Optional<String>(std::move(*id));
    }

    void StepDocumentHistory(ControlCall& call, DocumentUndoSources& sources, StringView id, size_t steps, bool undo) {
        const auto open = RequireHistory(sources, id);
        if (!open) {
            call.Fail(open.error());
            return;
        }
        const size_t from = open->history->GetPosition();
        const size_t target = undo ? from - eastl::min(steps, from) : eastl::min(from + steps, open->history->GetStepCount());
        DocumentUndoAnswer answer;
        if (target != from) {
            const std::expected<EditResult, ControlError> result = open->document->JumpTo(target);
            if (!result) {
                call.Fail(result.error());
                return;
            }
            if (*result != EditResult::NothingToDo) {
                answer.applied = target > from ? target - from : from - target;
                answer.dropped = *result == EditResult::StepDropped;
            }
        }
        // Asked again: the history a kind hands out is valid only until it changes the document, and a step has just been applied
        const std::expected<CommandHistory*, ControlError> after = open->document->GetHistory();
        if (!after) {
            call.Fail(after.error());
            return;
        }
        const CommandHistory& history = **after;
        answer.canRedo = history.CanRedo();
        answer.canUndo = history.CanUndo();
        answer.count = history.GetStepCount();
        answer.dirty = open->document->GetInfo().dirty;
        answer.document = TextView(id);
        answer.position = history.GetPosition();
        call.ReplyObject(answer);
    }

    void ListDocumentHistory(ControlCall& call, DocumentUndoSources& sources, StringView id, size_t limit) {
        const auto open = RequireHistory(sources, id);
        if (!open) {
            call.Fail(open.error());
            return;
        }
        const CommandHistory& history = *open->history;
        const size_t count = history.GetStepCount();
        const size_t first = count > limit ? count - limit : 0;
        const bool dirty = open->document->GetInfo().dirty;
        // Keys in byte order, as every hand-written answer has them
        call.Reply([&](JsonWriter& writer) {
            writer.BeginObject();
            writer.Member("canRedo", history.CanRedo());
            writer.Member("canUndo", history.CanUndo());
            writer.Member("count", count);
            writer.Member("dirty", dirty);
            writer.Member("document", id);
            writer.Member("position", history.GetPosition());
            writer.Key("saved");
            if (const Optional<size_t> saved = history.GetSavedPosition()) {
                writer.Value(*saved);
            } else {
                writer.Null();
            }
            writer.Key("steps");
            writer.BeginArray();
            for (size_t index = first; index < count; ++index) {
                const EditStep& step = history.GetStep(index);
                SceneHistoryStepAnswer answer;
                answer.applied = index < history.GetPosition();
                // A step the editor's own panel made has no author
                answer.author = step.author.empty() ? TextView(StringView("editor")) : TextView(StringView(step.author));
                answer.index = index;
                answer.label = TextView(StringView(step.label));
                answer.WriteJson(writer);
            }
            writer.EndArray();
            writer.Member("truncated", first > 0);
            writer.EndObject();
        });
    }

}  // namespace BECore
