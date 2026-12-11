#pragma once

#include <BECore/Animation/Tween.h>
#include <BECore/Clips/AnimationClip.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstddef>
#include <expected>

namespace BECore {

    class SceneNode;
    class TweenManager;

    /// What `PlayClip` hands to `TweenManager::Play`, and the name its log lines call the clip by
    struct ClipPlayOptions {
        float delay = 0.0f;                   ///< seconds before the clip starts, as `Play`'s
        MoveOnlyFunction<void()> onComplete;  ///< as `Play`'s
        MoveOnlyFunction<void()> onCancel;    ///< as `Play`'s
        StringView name;                      ///< the clip in a log line (the config name); only read during the call
    };

    /// What `PlayClip` made of the tracks: each is bound or skipped with one `LOG_ERROR`
    struct ClipBindReport {
        size_t resolved = 0;
        size_t skipped = 0;
        size_t events = 0;  ///< the events of the clip, all bound
    };

    /// A track that `PlayClip` would skip: its index in the clip, its path and the reason `PlayClip` logs
    struct ClipTrackFault {
        size_t track = 0;
        String path;
        String reason;
    };

    /// A track path split into its parts; the views point into the text that was parsed
    struct ClipPathParts {
        Vector<StringView> children;  ///< the names of `child/<name>/` segments, outermost first
        StringView component;         ///< the registered type name of a component of the last node
        StringView property;          ///< a property path of `PropertyPath.h`, relative to the component
    };

    /**
     * @brief Splits `[child/<name>/]*component/<Type>/<property path>` (`Clips/CLAUDE.md`, "Playing")
     *
     * A name has no `/` and no escape; the property path is all that follows the type, so it may hold a `/` inside a quoted key. The
     * error says what is wrong, without the path. Pure: no node, nothing interned.
     */
    [[nodiscard]] std::expected<ClipPathParts, String> ParseClipPath(StringView path);

    /**
     * @brief Plays @p clip on the nodes below @p root as one timeline of @p tweens (`TweenManager::Play`)
     *
     * Every track is bound once, here: its path is resolved to a field of a component, and a track that does not resolve is one `LOG_ERROR`
     * naming the clip, the track's index and path and the reason, and skipped; the rest plays. The handle is that of `Play`, so `Seek`,
     * `ScopedTween`, `co_await AwaitTween` and cancel work as for any tween. A clip that binds no track completes at once.
     *
     * The written components are held (not the nodes' places in the scene), so a node or component removed while the clip plays is written
     * to harmlessly. Every write is the field's checked `Set` (a `readonly` field, or a value outside its `range`, is refused in silence)
     * followed by `IComponent::OnPropertyWritten` with the top-level field's name. Nothing allocates after this call returns.
     */
    [[nodiscard]] IntrusivePtr<TweenHandle> PlayClip(TweenManager& tweens, SceneNode& root, const AnimationClip& clip, ClipPlayOptions options = {}, ClipBindReport* report = nullptr);

    /**
     * @brief The tracks of @p clip that `PlayClip` would skip below @p root, in track order, with the reasons it logs
     *
     * The same resolution as `PlayClip` (they share one function), run without a manager, a timeline, a write or a log line; it only reads the
     * tree, so a node that is not in a scene is as good as one that is. What `PlayClip` finds at play time, `content_validate` finds here.
     */
    [[nodiscard]] Vector<ClipTrackFault> CheckClip(const SceneNode& root, const AnimationClip& clip);

}  // namespace BECore
