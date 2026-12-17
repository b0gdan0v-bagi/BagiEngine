#pragma once

#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    class SceneDocument;
    class SceneEditHistory;

    /// Every loaded scene, the inactive ones too, asked on every request (`SceneManager::GetScenes()`); empty while there is no manager
    using SceneListProvider = MoveOnlyFunction<Span<const IntrusivePtr<Scene>>()>;

    /**
     * @brief The active scene as a document of the `doc_*` methods (`.claude/rules/control-document-api.md`)
     *
     * One document, `scene:<name>` of the scene @p activeScene gives now, open as long as there is one; the other scenes @p scenes lists are rows only
     * (`doc_list`), never open: the editor's Open Scene row switches to them. A write of an authored node is one step of the
     * history, which an undo takes back with the unsaved mark; no SceneEvents::SceneNodeEditedEvent is sent, which would mark a change no undo clears.
     * A save is that of `scene_save` (SaveSceneForClient).
     */
    class SceneDocumentSource final : public ContentDocumentSource {
    public:
        /// @p history and @p service outlive the source's use; @p configs may give null, and then the document has no file and no save. Without @p scenes
        /// only the active scene has a row
        SceneDocumentSource(SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history, ConfigManagerProvider configs, ControlService& service,
                            SceneListProvider scenes = {});
        ~SceneDocumentSource() override;

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::Scene;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override;
        /// `no_scene` for the file of the scene config while there is no scene
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override;
        [[nodiscard]] ContentDocument* Find(StringView id) override;

    private:
        UniquePtr<SceneDocument> _document;
    };

}  // namespace BECore
