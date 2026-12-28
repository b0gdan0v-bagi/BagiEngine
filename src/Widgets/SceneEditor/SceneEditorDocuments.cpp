#include "SceneEditorDocuments.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Widgets/SceneEditor/UINodeFileSession.h>

namespace BECore {

    void AppendSceneDocuments(Vector<EditorDocumentState>& out, const ConfigManager& manager, Scene& scene, bool sceneDirty, const UINodeFileSession& session) {
        out.push_back(MakeConfigDocument(manager, EditorDocumentKind::Scene, scene.GetName().ToStringView(), sceneDirty, ConfigNames::scene));
        for (const PoolString ref : session.PendingFiles(scene)) {
            out.push_back(MakeNodeFileDocument(manager.GetFileSystem(), ref));
        }
    }

    void AppendLeftSceneDocuments(Vector<EditorDocumentState>& out, const ConfigManager& manager, Span<const IntrusivePtr<Scene>> scenes, const Scene& active, const SceneEditHistory& history) {
        for (const IntrusivePtr<Scene>& scene : scenes) {
            if (scene.Get() != &active && history.IsDirty(*scene)) {
                EditorDocumentState row = MakeConfigDocument(manager, EditorDocumentKind::Scene, scene->GetName().ToStringView(), true, ConfigNames::scene);
                row.blocked = true;
                out.push_back(std::move(row));
            }
        }
    }

}  // namespace BECore
