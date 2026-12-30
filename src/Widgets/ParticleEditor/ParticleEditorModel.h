#pragma once

#include <BECore/Edit/SceneEditCapture.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/ParticleEditor/ParticlePresets.h>
#include <cstdint>

namespace BECore {

    class FileSystem;
    class ParticleEmitterComponent;
    class Scene;
    class SceneNode;
    struct SceneEditAppliedEvent;
    namespace ConfigEvents {
        struct ConfigChangedEvent;
    }
    struct SceneSelectionChangedEvent;

    /// A preset as the cells of a row of the Presets table
    struct ParticlePresetRow {
        BE_CLASS(ParticlePresetRow)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String origin;  ///< `Engine` or `App`: the file the preset comes from
    };

    /// What `ParticleEditorPanel.xml` binds to: the panel's own state. The effect itself is the second source, `ParticleEditorModel::kEffectSource`
    struct ParticleEditorView {
        BE_CLASS(ParticleEditorView)

        BE_REFLECT_FIELD bool hasEmitter = false;  ///< the primary selected node has a `ParticleEmitterComponent`
        BE_REFLECT_FIELD bool noEmitter = true;
        BE_REFLECT_FIELD bool locked = false;   ///< the node is locked, or made at run time while the scenes are edited: this panel's rows are not drawn
        BE_REFLECT_FIELD String lockedText;     ///< why, as `HierarchyModel::EditRefusal` says it; empty while not `locked`
        BE_REFLECT_FIELD bool canEdit = false;  ///< `hasEmitter` and not `locked`: what the effect's rows and every write of the panel ask for
        BE_REFLECT_FIELD String nodeName;       ///< the name of that node; empty with no emitter
        BE_REFLECT_FIELD bool paused = false;   ///< the preview is held: the particles stay drawn and frozen
        BE_REFLECT_FIELD Vector<ParticlePresetRow> presets;
        BE_REFLECT_FIELD String presetName;         ///< the text of the panel's input: what Save would name the preset
        BE_REFLECT_FIELD bool saveAsValid = false;  ///< `presetName` is a name `ParticlePresets::IsValidName` accepts
        BE_REFLECT_FIELD String presetStatus;       ///< what the last preset command did, or why it refused; empty at the start
    };

    /**
     * @brief The model of the Particle Editor asset: follows the primary selected node's emitter and records what the panel writes into its effect
     *
     * **The target is held by id.** The selection event's pointers live for the event only, so `Update` finds the node again at every frame.
     *
     * **A panel edit is one step**, begun in `Update` and committed in `EndUpdate` after the panel's draw of the same frame, so what the inspector writes
     * later in the frame stays out of it. The model never seals a step.
     *
     * **The preview drives the real component**, and a preview the model started is reset when it lets go of the emitter, so a Play never inherits its
     * particles or a consumed one-shot.
     *
     * Sources, preview and presets: `src/Widgets/ParticleEditor/CLAUDE.md`.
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

        /// The files the presets are read from and saved to; `CoreManager`'s unless a test sets another before the panel opens. It must outlive the model
        void SetFileSystem(const FileSystem& fileSystem);

        [[nodiscard]] const ParticlePresets& GetPresets() const {
            return _presets;
        }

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
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);

        /// Finds the node and its emitter again in the active scene; drops them (and an open edit) when they are gone. Returns the scene while an emitter is held
        Scene* Resolve();
        /// Lets go of the emitter (it is reset first) and ends the open edit with no step
        void DropEmitter();
        /// Ends the open edit with no step and releases what the capture holds
        void DropEdit();
        /// `ResetPreview` of the held emitter when the model started its preview: the state it was attached in
        void EndPreview();
        void ShowState(const SceneNode* node);
        /// `Clear()` and `Play()` the held emitter and resume the preview
        void Restart();
        void ApplyPreset(StringView name);
        void SavePreset();
        void RebuildPresetRows();
        void SetStatus(StringView text);

        ParticleEditorView _view;
        ParticlePresets _presets;
        uint64_t _rowsVersion = 0;  ///< the version of `_presets` the rows were made from
        PanelSourceHandle _effectSource;
        IntrusivePtr<ParticleEmitterComponent> _emitter;
        bool _previewing = false;  ///< `Resolve` played `_emitter` in the Edit state, so `EndPreview` resets it
        SceneEditCapture _capture;
        String _mergeTarget;  ///< `particleEffect:<node id>`, made when the target changes so a frame makes no string
        PoolString _shownName;
        uint64_t _sceneRoot = 0;  ///< the runtime id of the root of the scene of the selection; 0 for none
        uint64_t _nodeId = 0;     ///< the runtime id of the primary selected node; 0 for none
        bool _editOpen = false;   ///< `Update` began an edit that `EndUpdate` has not committed
        bool _open = false;       ///< the panel is open: a closed one holds no emitter, so it neither starts a preview nor leaves one running
    };

}  // namespace BECore
