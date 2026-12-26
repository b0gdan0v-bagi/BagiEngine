#pragma once

#include <BECore/Animation/Easing.h>
#include <BECore/Animation/Tween.h>
#include <BECore/Clips/AnimationClip.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ClipMixer;
    class SceneNode;
    class TweenManager;
    struct ClipMixerAccess;

    /// One field of one component object that the layers of a mixer write: it holds the samples of the layers and writes their blend (ClipMixer.cpp)
    class ClipChannel : public RefCountedNonAtomic {
    public:
        virtual ~ClipChannel() = default;

        /// Writes the blend of the samples that count now, or nothing when none does
        virtual void Recompute() = 0;
        /// Drops the samples of layers that were removed
        virtual void DropRemoved() = 0;
        [[nodiscard]] virtual bool IsEmpty() const = 0;

        [[nodiscard]] ClipTrackKind GetKind() const {
            return _kind;
        }
        [[nodiscard]] const void* GetObject() const {
            return _object;
        }
        [[nodiscard]] size_t GetOffset() const {
            return _offset;
        }

    protected:
        ClipChannel(ClipTrackKind kind, const void* object, size_t offset) : _kind(kind), _object(object), _offset(offset) {}

    private:
        ClipTrackKind _kind;
        const void* _object;
        size_t _offset;
    };

    /**
     * @brief A clip played through a `ClipMixer`: its weight, and the handle of its clip
     *
     * Kept by the caller (a mixer holds it too, until it is removed). A layer belongs to the mixer that made it; once removed it is
     * not alive, its weight cannot change, and its handle is cancelled.
     */
    class ClipLayer : public RefCountedNonAtomic {
    public:
        [[nodiscard]] float GetWeight() const {
            return _weight;
        }
        /// The tween of the clip (of `TweenManager::Play`): `Seek`, `SetSpeed`, `GetTime`, `co_await AwaitTween` are its own. Null only for a layer being made
        [[nodiscard]] const IntrusivePtr<TweenHandle>& GetHandle() const {
            return _handle;
        }
        /// False once the layer is removed (`ClipMixer::Remove`, `Clear`), also while the removal waits for the end of a write that is running
        [[nodiscard]] bool IsAlive() const {
            return _alive;
        }
        /// True while a `ClipMixer::Fade` of the weight runs
        [[nodiscard]] bool IsFading() const {
            return _fade && !_fade->IsFinished();
        }
        /// The number of this layer's start in its mixer: of two equal votes the later layer wins
        [[nodiscard]] uint64_t GetOrder() const {
            return _order;
        }

    private:
        friend class ClipMixer;
        friend struct ClipMixerAccess;

        float _weight = 0.0f;
        uint64_t _order = 0;
        bool _alive = true;
        IntrusivePtr<TweenHandle> _handle;
        IntrusivePtr<TweenHandle> _fade;  ///< the running `Fade` of the weight, if any
        ClipMixer* _mixer = nullptr;
        Vector<ClipChannel*> _channels;  ///< the channels this layer feeds; the mixer owns them
    };

    /**
     * @brief Plays several clips on the same nodes at weights and writes the blend of what they sample
     *
     * A clip played through `Play` is a **layer**: the same timeline `PlayClip` makes (one `Timeline` of `TweenManager::Play`, so its handle
     * is an ordinary one), but its tracks do not write their fields. Each hands its value to a **channel**, one field of one component
     * object (two layers whose paths reach the same field share it), and the channel writes the blend of the values of the layers that
     * count. A layer **counts** on a channel when it has handed a value at least once (a track holds its first key from time 0, so that
     * is its first frame) and its weight is above 0; a layer whose clip ended keeps counting with its last value until it is removed.
     *
     * - No layer counts: nothing is written, the field keeps its value.
     * - One counts: its value, exactly (not divided by its weight).
     * - Several count: `float`, `Vec2` and the angles of a `Rotation` track take the mean weighted by the weights, `Color` the same per
     *   channel rounded to the nearest and clamped to 0..255, `bool` the value of the heaviest, a tie to the layer started later. The
     *   weights need not add up to 1.
     *
     * A channel is recomputed after every value a track hands over and after every change of a weight or removal of a layer, so whichever
     * tween runs last in a frame leaves the right field; a field that two layers write is therefore written twice in a frame, and
     * `OnPropertyWritten` hears both. Every write is the compiled property's checked `Set` and then `IComponent::OnPropertyWritten`, as in `PlayClip`.
     *
     * **Lifetime.** A channel holds its component, a setter holds its slot, so a component removed from its node, or a node destroyed,
     * while layers play is written to harmlessly. The cycle `owner -> mixer -> channel -> component` (a component that owns the mixer and
     * is the target of one of its clips) is broken by the owner calling `Clear()` when it is detached; `Remove` drops the layer's slots from
     * the channels, so a removed layer leaves nothing behind.
     *
     * **Re-entrance.** A write calls `OnPropertyWritten`, a cancel calls `onCancel`: both may call `SetWeight`, `Remove`, `Clear` or `Play`
     * on the same mixer. While any write or cancel of the mixer is on the stack a removal only marks the layer (it stops counting at once) and the
     * lists are compacted when the outermost call returns, so no list is erased while it is walked. The mixer must outlive such a call.
     *
     * **No allocation after `Play` returns:** advancing a layer, `Seek`, `SetWeight` and `Remove` allocate nothing; a layer added later grows the lists
     * at its own `Play`.
     *
     * Main thread only, like the scene and the tweens. The clip stays a plain `PlayClip` for code that wants one clip.
     */
    class ClipMixer : public RefCountedNonAtomic {
    public:
        /// The most layers a mixer holds: a call from content or a binding in a loop cannot grow it without end
        static constexpr size_t kMaxLayers = 8;

        ClipMixer() = default;
        ClipMixer(const ClipMixer&) = delete;
        ClipMixer& operator=(const ClipMixer&) = delete;
        ~ClipMixer();

        /// Whether a layer takes @p weight: a finite number in 0..1
        [[nodiscard]] static bool IsValidWeight(float weight);

        /**
         * @brief Plays @p clip below @p root as a layer of weight @p weight
         *
         * Tracks are bound as `PlayClip` binds them (one `LOG_ERROR` per track that does not resolve, counted in @p report); a layer with
         * no resolved track is a timeline of no length that completes at once and never counts. Null, with nothing started, for a
         * @p weight that is not finite or is outside 0..1, and for a mixer that holds `kMaxLayers` layers already (one `LOG_ERROR` that says so).
         */
        [[nodiscard]] IntrusivePtr<ClipLayer> Play(TweenManager& tweens, SceneNode& root, const AnimationClip& clip, ClipPlayOptions options, float weight, ClipBindReport* report = nullptr);

        /// Sets the weight and rewrites the fields the layer feeds at once from the stored values; a running `Fade` of the layer is cancelled. False,
        /// nothing changed, for a weight that is not finite or outside 0..1, and for a layer that is removed or belongs to another mixer
        bool SetWeight(ClipLayer& layer, float weight);

        /**
         * @brief Moves the weight of @p layer from where it is to @p weight in @p seconds, eased by @p ease
         *
         * An ordinary `TweenManager::Start<float>` of @p tweens, so `CancelAll`, `Clear` and a paused game act on it as on any tween; its setter
         * is what `SetWeight` does, so the channels are rewritten at every frame of it and its last call is exactly @p weight. Its seconds are game
         * time: the `SetSpeed` of the layer's clip does not scale them. A `Fade` or a `SetWeight` of the same layer cancels the running one
         * (a cancelled fade completes nothing, so its @p removeAtEnd does not happen); `Remove` and `Clear` cancel it too.
         *
         * @p removeAtEnd removes the layer when the fade completes and needs @p weight to be 0. @p seconds that is 0, negative or not finite is
         * `SetWeight` at once (and the removal at once). False, nothing changed, for a @p weight that is not finite or outside 0..1, a
         * @p removeAtEnd with another target, and a layer that is removed or belongs to another mixer.
         */
        bool Fade(TweenManager& tweens, ClipLayer& layer, float weight, float seconds, EaseType ease = EaseType::Linear, bool removeAtEnd = false);

        /**
         * @brief Fades @p incoming to 1 and every other layer to 0 over @p seconds with one ease, and removes the others when they get there
         *
         * With @p incoming started at 0 and one other layer at 1 the two weights add up to 1 at every frame of a linear cross-fade, so the field
         * goes from one clip to the other without a jump. Start @p incoming with weight 0: it has no sample before its first frame, so its first
         * key is never written ahead of its weight. @p seconds that is 0, negative or not finite removes the others at once and sets @p incoming to 1.
         * A cross-fade that starts while another runs takes over every layer from the weight it has (see `Fade`). False for a layer that is
         * removed or belongs to another mixer.
         */
        bool CrossFade(TweenManager& tweens, ClipLayer& incoming, float seconds, EaseType ease = EaseType::Linear);

        /// Cancels the clip of @p layer and drops its values: each field it fed takes the blend of the other layers, or keeps its value when none is left
        void Remove(ClipLayer& layer);

        /// Removes every layer without writing any field (they keep their values) and frees every component the channels held
        void Clear();

        /// The layers that are not removed
        [[nodiscard]] size_t GetLayerCount() const {
            return _aliveLayers;
        }

    private:
        friend struct ClipMixerAccess;

        /// Frees what removed layers left: their slots, their channels that nobody feeds, the layers. Only outside every walk
        void Compact();
        /// Marks @p layer removed and cancels its clip and its fade; the channels it fed are not rewritten
        void Kill(ClipLayer& layer);
        /// Stores @p weight on @p layer and rewrites the channels it feeds; no check, no cancel of a fade
        void ApplyWeight(ClipLayer& layer, float weight);

        Vector<IntrusivePtr<ClipLayer>> _layers;
        Vector<IntrusivePtr<ClipChannel>> _channels;
        size_t _aliveLayers = 0;
        uint64_t _nextOrder = 0;
        size_t _walking = 0;  ///< writes and cancels of this mixer on the stack
        bool _compactPending = false;
    };

}  // namespace BECore
