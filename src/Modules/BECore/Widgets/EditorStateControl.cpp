#include "EditorStateControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlTypes.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/EditorStateAnswers.h>
#include <BECore/Widgets/WidgetManager.h>

namespace BECore {

    namespace {

        /// BECore names no game: the type of the `app` root is what tells a data-only game from a C++ one
        void HandleEditorState(ControlCall& call, EditorDocuments& documents, const ControlRoots& roots) {
            if (CoreManager::GetWidgetManager().GetMode() != RunMode::Editor) {
                call.Fail(EditorControlErrors::kNotEditor, "the editor panels exist only in the Editor run mode");
                return;
            }
            const Vector<EditorDocumentState> states = documents.Collect();
            EditorStateAnswer answer;
            answer.documents.reserve(states.size());
            for (const EditorDocumentState& state : states) {
                EditorStateDocument item;
                item.dirty = state.dirty;
                item.file = TextView(state.file);
                item.id = TextView(state.id);
                item.kind = EditorDocumentKindName(state.kind);
                item.name = TextView(state.name);
                item.path = TextView(state.path);
                answer.anyDirty = answer.anyDirty || state.dirty;
                answer.documents.push_back(item);
            }
            const TypedRef game = roots.Resolve(kAppRootName);
            if (game) {
                answer.appType = TextView(game.type->Name());
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterEditorStateControl(ControlService& service, EditorDocuments& documents) {
        service.RegisterHandler("editor_state", [&documents, &service](ControlCall& call) { HandleEditorState(call, documents, service.Roots()); });
        service.DescribeMethod("editor_state", {"The documents of the editor panels (scene, node files, selected config, sprite library) with their unsaved flags, and appType (the type of the "
                                                "object of the control root); fails with not_editor in the Game mode",
                                                {},
                                                /*quiet=*/true});
    }

}  // namespace BECore
