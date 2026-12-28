#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/EditorDocuments.h>

namespace BECore {

    class ConfigManager;
    class Scene;
    class SceneEditHistory;
    class UINodeFileSession;

    /**
     * @brief Appends the documents of the Scene Editor: the scene (`SceneConfig`, dirty as the Save button says) and one node file per file the pending UI edits would patch
     *
     * No ImGui, and a panel that is closed reports too: the flags are data, not drawn state.
     */
    void AppendSceneDocuments(Vector<EditorDocumentState>& out, const ConfigManager& manager, Scene& scene, bool sceneDirty, const UINodeFileSession& session);

    /**
     * @brief Appends a dirty row for every scene of @p scenes but @p active that @p history still holds unsaved
     *
     * The rows are blocked, as only the active scene is saved: a question about leaving names them, and Save All does not promise them.
     */
    void AppendLeftSceneDocuments(Vector<EditorDocumentState>& out, const ConfigManager& manager, Span<const IntrusivePtr<Scene>> scenes, const Scene& active, const SceneEditHistory& history);

}  // namespace BECore
