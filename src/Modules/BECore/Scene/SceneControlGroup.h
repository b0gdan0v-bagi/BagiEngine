#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Utils/EnumUtils.h>

namespace BECore {

    class ControlCall;
    class SceneEditHistory;

    /// What an open group refuses of a call: nothing (`Nothing`), a call of anyone but the owner (`Others`: it writes the scene or changes which scene is
    /// open), or everybody's (`Never`: it saves, takes back what the group's commands address, or may drop the group)
    CORE_ENUM(SceneGroupRule, uint8_t, Nothing, Others, Never)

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
     * `scene_save`, `files_apply`, `asset_delete` and `doc_save` of all, the owner included, with `edit_open`. A group of another scene than the active one is stale: the next write drops it
     * (SceneEditHistory::Bind), so the gate lets everything through. Code that is no control call (the inspector) is never refused and joins the group.
     *
     * `editor_command` is not judged here: the rule is the command row's, and the module that owns the table asks RefuseInOpenGroup().
     *
     * A connection that ends inside its group rolls it back (a client end hook of @p service), a group of a scene that is no longer active is dropped instead.
     *
     * @p service must outlive any use of @p history, and so must @p history the handlers. Shapes and codes: `.claude/rules/control-scene-api.md`.
     * Registering twice replaces the handlers and the gate.
     */
    void RegisterSceneGroupControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history);

    /**
     * @brief The question the gate of RegisterSceneGroupControl() asks, for a call whose @p rule only the caller knows: the `edit_open` of @p call, or
     * nothing. Nothing while no group of @p activeScene is open.
     */
    [[nodiscard]] Optional<ControlError> RefuseInOpenGroup(const SceneEditHistory& history, Scene* activeScene, const ControlCall& call, SceneGroupRule rule);

}  // namespace BECore
