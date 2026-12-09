#pragma once

#include <BECore/Edit/SceneEditCapture.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    class ParticleEmitterComponent;
    class Scene;
    class SceneNode;
    struct SceneEditAppliedEvent;
    struct SceneSelectionChangedEvent;

    /// What `ParticleEditorPanel.xml` binds to: the panel's own state. The effect itself is the second source, `ParticleEditorModel::kEffectSource`
    struct ParticleEditorView {
        BE_CLASS(ParticleEditorView)

        BE_REFLECT_FIELD bool hasEmitter = false;  ///< the primary selected node has a `ParticleEmitterComponent`
        BE_REFLECT_FIELD bool noEmitter = true;
        BE_REFLECT_FIELD bool locked = false;   ///< the node has `EditorFlags::Locked`: the inspector edits nothing of it, so this panel's rows are not drawn
        BE_REFLECT_FIELD bool canEdit = false;  ///< `hasEmitter` and not `locked`: what the effect's rows and every write of the panel ask for
        BE_REFLECT_FIELD String nodeName;       ///< the name of that node; empty with no emitter
        BE_REFLECT_FIELD bool paused = false;   ///< the preview is held: the particles stay drawn and frozen
    };

    /**
     * @brief The model of the Particle Editor asset: follows the primary selected node's emitter and records what the panel writes into its effect
     *
     * The asset has two sources. `GetObject()` is the `ParticleEditorView`; the live `_effect` of the emitter is registered as `kEffectSource` in the global
     * `PanelDataSources`, so the panel's rows are `PanelField`s over the component's own field and no copy has to be kept in step with the inspector, an undo
     * or a control client. The provider answers at every read and gives an empty `TypedRef` while there is no emitter.
     *
     * **The target is held by id.** The selection event's pointers live for the event only, so the model keeps the runtime ids of the scene's root and of the
     * node, and `Update` finds the node again in the active scene at every frame (a node or a scene that an undo, a Play, a Stop or a control client replaced is
     * a different object under the same id, or none). The emitter it holds (`GetEmitter`) is what that lookup found last.
     *
     * **A panel edit is one step.** `Update` begins an edit of the emitter on a capture of the model's own and `EndUpdate`, which the widget calls after
     * the panel's draw of the same frame, commits it with a merge target made of the node and `effect`, so a drag over several frames is one step until the scene
     * editor seals the gesture. Committing in `EndUpdate` and not at the next `Update` keeps what the inspector writes later in the frame out of this step: it
     * has a capture of its own. The model never seals a step.
     *
     * **The preview drives the real component.** While the scenes are edited no scene update runs, so `Update` advances the held emitter by the frame time
     * (`Advance`) and the Viewport's own scene draw shows it. The emitter is put back to the state it was attached in (`ResetPreview`) whenever the model
     * lets go of it, so a Play never inherits the preview's particles or a consumed one-shot.
     */
    class ParticleEditorModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(ParticleEditorModel)
    public:
        /// The name of the source the panel binds the effect rows to
        static constexpr StringView kEffectSource = "particleEffect";

        ParticleEditorModel() = default;
        ~ParticleEditorModel() override;

        [[nodiscard]] TypedRef GetObject() override;
        void Initialize() override;
        void Update() override;
        void EndUpdate() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// Steps the preview of the held emitter by @p dt seconds; nothing while there is none or the preview is paused. `Update` calls it with the frame time
        /// while the scenes are edited; a test calls it with a fixed one
        void Advance(float dt);

        [[nodiscard]] const ParticleEditorView& GetView() const {
            return _view;
        }

        /// The emitter of the selected node as the last `Update` or event left it; null for none. Not kept by the caller
        [[nodiscard]] ParticleEmitterComponent* GetEmitter() const {
            return _emitter.Get();
        }

    private:
        void OnSelectionChanged(const SceneSelectionChangedEvent& event);
        void OnSceneObjectsReplaced();
        void OnEditApplied(const SceneEditAppliedEvent& event);

        /// Finds the node and its emitter again in the active scene; drops them (and an open edit) when they are gone. Returns the scene while an emitter is held
        Scene* Resolve();
        /// Lets go of the emitter (it is reset first) and ends the open edit with no step
        void DropEmitter();
        /// Ends the open edit with no step and releases what the capture holds
        void DropEdit();
        /// `ResetPreview` of the held emitter, if any: the state it was attached in
        void EndPreview();
        void ShowState(const SceneNode* node);

        ParticleEditorView _view;
        PanelSourceHandle _effectSource;
        IntrusivePtr<ParticleEmitterComponent> _emitter;
        SceneEditCapture _capture;
        String _mergeTarget;  ///< `particleEffect:<node id>`, made when the target changes so a frame makes no string
        PoolString _shownName;
        uint64_t _sceneRoot = 0;  ///< the runtime id of the root of the scene of the selection; 0 for none
        uint64_t _nodeId = 0;     ///< the runtime id of the primary selected node; 0 for none
        bool _editOpen = false;   ///< `Update` began an edit that `EndUpdate` has not committed
        bool _open = false;       ///< the panel is open: a closed one holds no emitter, so it neither starts a preview nor leaves one running
    };

}  // namespace BECore
