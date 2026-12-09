#pragma once

#include <BECore/Scene/SceneControl.h>

namespace BECore {

    class SceneEditHistory;

    namespace SceneControlErrors {
        /// Another client's group is open, or the call is one that no client may make while a group is open
        inline constexpr StringView kEditOpen = "edit_open";
        /// No group of the active scene to commit or roll back
        inline constexpr StringView kNoEdit = "no_edit";
    }  // namespace SceneControlErrors

    namespace SceneControlLimits {
        /// Longest `label` of `edit_begin`, in bytes
        inline constexpr size_t kMaxEditLabelBytes = 128;
    }  // namespace SceneControlLimits

    /**
     * @brief Registers the control API methods of an edit group over the history of the active scene: `edit_begin`, `edit_commit` and `edit_rollback`, and
     * the call gate that keeps the group's scene to its owner while it is open.
     *
     * The writes of a client between `edit_begin` and `edit_commit` are one step of @p history, which a rollback takes back without a trace. While a group
     * of the active scene is open the gate refuses the scene's writes (and `doc_set`, `artgen_accept`) of every client but the owner, and `undo`, `redo`,
     * `scene_save` and `doc_save` of all, the owner included, with `edit_open`. A group of another scene than the active one is stale: the next write drops it
     * (SceneEditHistory::Bind), so the gate lets everything through. Code that is no control call (the inspector) is never refused and joins the group.
     *
     * A connection that ends inside its group rolls it back (a client end hook of @p service), a group of a scene that is no longer active is dropped instead.
     *
     * @p service must outlive any use of @p history, and so must @p history the handlers. Shapes and codes: `.claude/rules/control-scene-api.md`.
     * Registering twice replaces the handlers and the gate.
     */
    void RegisterSceneGroupControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history);

}  // namespace BECore
