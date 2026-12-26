#include "ClipMixer.h"

#include <BECore/Animation/Timeline.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/Clips/ClipBinder.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <cmath>

namespace BECore {

    namespace {

        template <typename T>
        class TypedChannel;

        template <typename T>
        constexpr ClipTrackKind KindOf() {
            if constexpr (std::is_same_v<T, float>) {
                return ClipTrackKind::Float;
            } else if constexpr (std::is_same_v<T, bool>) {
                return ClipTrackKind::Bool;
            } else if constexpr (std::is_same_v<T, Color>) {
                return ClipTrackKind::Color;
            } else if constexpr (std::is_same_v<T, Vec2>) {
                return ClipTrackKind::Vec2;
            } else {
                static_assert(std::is_same_v<T, Vec3>);
                return ClipTrackKind::Rotation;
            }
        }

    }  // namespace

    /// What the mixer's helpers in this file may reach: its lists, its walk counter and the channels of a layer
    struct ClipMixerAccess {
        static void EnterWalk(ClipMixer& mixer) {
            ++mixer._walking;
        }

        static void LeaveWalk(ClipMixer& mixer) {
            if (--mixer._walking == 0 && mixer._compactPending) {
                mixer.Compact();
            }
        }

        /// The channel of the field @p target names, made when no layer has named it yet
        template <typename T>
        static TypedChannel<T>& ChannelFor(ClipMixer& mixer, ClipBinding::TrackTarget<T>&& target);

        static void NoteChannel(ClipLayer& layer, ClipChannel& channel) {
            if (std::find(layer._channels.begin(), layer._channels.end(), &channel) == layer._channels.end()) {
                layer._channels.push_back(&channel);
            }
        }
    };

    namespace {

        /// While a write or a cancel of the mixer is on the stack: a removal waits for the end of the outermost one
        class WalkScope {
        public:
            explicit WalkScope(ClipMixer& mixer) : _mixer(mixer) {
                ClipMixerAccess::EnterWalk(_mixer);
            }
            WalkScope(const WalkScope&) = delete;
            WalkScope& operator=(const WalkScope&) = delete;
            ~WalkScope() {
                ClipMixerAccess::LeaveWalk(_mixer);
            }

        private:
            ClipMixer& _mixer;
        };

        /// The value one layer last handed to one channel. The setters of the layer's clip hold it; the channel lists it. `Detach` cuts both ways,
        /// so a setter that outlives the layer (a cancelled tween the manager still owns) touches nothing
        template <typename T>
        class ClipSlot : public RefCountedNonAtomic {
        public:
            ClipSlot(ClipLayer& layer, ClipMixer& mixer, TypedChannel<T>& channel) : _layer(&layer), _mixer(&mixer), _channel(&channel) {}

            void Write(const T& value) {
                if (!IsAttached()) {
                    return;
                }
                _value = value;
                _written = true;
                const WalkScope walk(*_mixer);
                _channel->Recompute();
            }

            /// A layer counts once it has handed a value and has weight
            [[nodiscard]] bool Counts() const {
                return IsAttached() && _written && _layer->GetWeight() > 0.0f;
            }
            [[nodiscard]] bool IsAttached() const {
                return _layer != nullptr && _layer->IsAlive();
            }
            [[nodiscard]] bool IsOf(const ClipLayer& layer) const {
                return _layer == &layer;
            }
            [[nodiscard]] const T& Value() const {
                return _value;
            }
            [[nodiscard]] float Weight() const {
                return _layer->GetWeight();
            }
            [[nodiscard]] uint64_t Order() const {
                return _layer->GetOrder();
            }
            void Detach() {
                _layer = nullptr;
                _mixer = nullptr;
                _channel = nullptr;
            }

        private:
            ClipLayer* _layer;
            ClipMixer* _mixer;
            TypedChannel<T>* _channel;
            T _value{};
            bool _written = false;
        };

        template <typename T>
        constexpr size_t kLanes = std::is_same_v<T, float> ? 1 : (std::is_same_v<T, Vec2> ? 2 : (std::is_same_v<T, Vec3> ? 3 : 4));

        /// The components of @p value as doubles, so the weighted sums lose nothing a float would
        inline void ToLanes(float value, double* lanes) {
            lanes[0] = value;
        }
        inline void ToLanes(const Vec2& value, double* lanes) {
            lanes[0] = value.x;
            lanes[1] = value.y;
        }
        inline void ToLanes(const Vec3& value, double* lanes) {
            lanes[0] = value.x;
            lanes[1] = value.y;
            lanes[2] = value.z;
        }
        inline void ToLanes(const Color& value, double* lanes) {
            lanes[0] = value.r;
            lanes[1] = value.g;
            lanes[2] = value.b;
            lanes[3] = value.a;
        }

        template <typename T>
        T FromLanes(const double* lanes) {
            if constexpr (std::is_same_v<T, float>) {
                return static_cast<float>(lanes[0]);
            } else if constexpr (std::is_same_v<T, Vec2>) {
                return Vec2{static_cast<float>(lanes[0]), static_cast<float>(lanes[1])};
            } else if constexpr (std::is_same_v<T, Vec3>) {
                return Vec3{static_cast<float>(lanes[0]), static_cast<float>(lanes[1]), static_cast<float>(lanes[2])};
            } else {
                // Rounded to nearest, halves away from zero, as `Lerp(Color)`
                const auto channel = [](double value) { return static_cast<unsigned char>(std::clamp(std::round(value), 0.0, 255.0)); };
                return Color{channel(lanes[0]), channel(lanes[1]), channel(lanes[2]), channel(lanes[3])};
            }
        }

        template <typename T>
        class TypedChannel final : public ClipChannel {
        public:
            explicit TypedChannel(ClipBinding::TrackTarget<T>&& target) : ClipChannel(KindOf<T>(), target.object, target.property.Offset()), _target(std::move(target)) {}

            /// The slot of @p layer on this channel: a layer that names the field twice has one, the later write of a frame wins as on the plain path
            IntrusivePtr<ClipSlot<T>> SlotFor(ClipLayer& layer, ClipMixer& mixer) {
                for (const IntrusivePtr<ClipSlot<T>>& slot : _slots) {
                    if (slot->IsOf(layer)) {
                        return slot;
                    }
                }
                IntrusivePtr<ClipSlot<T>> slot = New<ClipSlot<T>>(layer, mixer, *this);
                _slots.push_back(slot);
                return slot;
            }

            void Recompute() override {
                size_t counting = 0;
                const ClipSlot<T>* only = nullptr;
                for (const IntrusivePtr<ClipSlot<T>>& slot : _slots) {
                    if (slot->Counts()) {
                        ++counting;
                        only = slot.Get();
                    }
                }
                if (counting == 0) {
                    return;
                }
                // The write is last: OnPropertyWritten may call back into the mixer, and nothing of this walk is used after it
                _target.Write(counting == 1 ? only->Value() : Blend());
            }

            void DropRemoved() override {
                size_t kept = 0;
                for (size_t index = 0; index < _slots.size(); ++index) {
                    if (!_slots[index]->IsAttached()) {
                        _slots[index]->Detach();
                    } else if (kept++ != index) {
                        _slots[kept - 1] = std::move(_slots[index]);
                    }
                }
                _slots.resize(kept);
            }

            [[nodiscard]] bool IsEmpty() const override {
                return _slots.empty();
            }

        private:
            /// Of two or more counting layers
            T Blend() const {
                if constexpr (std::is_same_v<T, bool>) {
                    const ClipSlot<T>* heaviest = nullptr;
                    for (const IntrusivePtr<ClipSlot<T>>& slot : _slots) {
                        if (slot->Counts() && (heaviest == nullptr || slot->Weight() > heaviest->Weight() || (slot->Weight() == heaviest->Weight() && slot->Order() > heaviest->Order()))) {
                            heaviest = slot.Get();
                        }
                    }
                    return heaviest->Value();
                } else {
                    double sums[kLanes<T>] = {};
                    double total = 0.0;
                    for (const IntrusivePtr<ClipSlot<T>>& slot : _slots) {
                        if (!slot->Counts()) {
                            continue;
                        }
                        double lanes[kLanes<T>];
                        ToLanes(slot->Value(), lanes);
                        const double weight = slot->Weight();
                        for (size_t lane = 0; lane < kLanes<T>; ++lane) {
                            sums[lane] += weight * lanes[lane];
                        }
                        total += weight;
                    }
                    for (double& sum : sums) {
                        sum /= total;
                    }
                    return FromLanes<T>(sums);
                }
            }

            ClipBinding::TrackTarget<T> _target;
            Vector<IntrusivePtr<ClipSlot<T>>> _slots;
        };

        /// Where a mixed clip's samples go: into a slot of the layer on the channel of the field
        struct MixedSink {
            ClipMixer& mixer;
            ClipLayer& layer;

            template <typename T>
            auto MakeSetter(ClipBinding::TrackTarget<T>&& target) {
                TypedChannel<T>& channel = ClipMixerAccess::ChannelFor<T>(mixer, std::move(target));
                ClipMixerAccess::NoteChannel(layer, channel);
                return [slot = channel.SlotFor(layer, mixer)](const T& value) { slot->Write(value); };
            }

            /// Audible while the layer is alive and has weight, as a field of it writes only then. The gate holds the layer by a counted
            /// pointer: the callback sits in the layer's own timeline, which lives in the tween manager until the clip ends or the layer's
            /// removal cancels it, and the layer holds only the handle (the state of a running tween is in the manager), so there is no cycle
            auto MakeGate() const {
                return [layer = IntrusivePtr<ClipLayer>(&layer)] { return layer->IsAlive() && layer->GetWeight() > 0.0f; };
            }
        };

    }  // namespace

    template <typename T>
    TypedChannel<T>& ClipMixerAccess::ChannelFor(ClipMixer& mixer, ClipBinding::TrackTarget<T>&& target) {
        const size_t offset = target.property.Offset();
        for (const IntrusivePtr<ClipChannel>& channel : mixer._channels) {
            if (channel->GetKind() == KindOf<T>() && channel->GetObject() == target.object && channel->GetOffset() == offset) {
                return static_cast<TypedChannel<T>&>(*channel);
            }
        }
        IntrusivePtr<TypedChannel<T>> channel = New<TypedChannel<T>>(std::move(target));
        mixer._channels.push_back(channel);
        return *channel;
    }

    ClipMixer::~ClipMixer() {
        // Nothing can walk a mixer that is being destroyed; a cancel callback that calls back finds the layers dead and only marks
        ++_walking;
        for (size_t index = 0; index < _layers.size(); ++index) {
            const IntrusivePtr<ClipLayer> layer = _layers[index];
            if (layer->_alive) {
                Kill(*layer);
            }
        }
        --_walking;
        Compact();
    }

    bool ClipMixer::IsValidWeight(float weight) {
        return std::isfinite(weight) && weight >= 0.0f && weight <= 1.0f;
    }

    IntrusivePtr<ClipLayer> ClipMixer::Play(TweenManager& tweens, SceneNode& root, const AnimationClip& clip, ClipPlayOptions options, float weight, ClipBindReport* report) {
        if (!IsValidWeight(weight)) {
            return {};
        }
        if (_aliveLayers >= kMaxLayers) {
            LOG_ERROR("Clip '{}': a mixer holds at most {} layers", options.name.empty() ? ClipBinding::kUnnamedClip : options.name, kMaxLayers);
            return {};
        }
        IntrusivePtr<ClipLayer> layer = New<ClipLayer>();
        layer->_weight = weight;
        layer->_order = _nextOrder++;
        layer->_mixer = this;
        _layers.push_back(layer);
        ++_aliveLayers;

        MixedSink sink{*this, *layer};
        Timeline timeline;
        ClipBinding::BindScope scope{options.configs};
        const ClipBindReport counts = ClipBinding::BindClip(timeline, sink, root, clip, options.name, scope);
        if (report != nullptr) {
            *report = counts;
        }
        layer->_handle = tweens.Play(std::move(timeline), options.delay, std::move(options.onComplete), std::move(options.onCancel));
        return layer;
    }

    bool ClipMixer::SetWeight(ClipLayer& layer, float weight) {
        if (!IsValidWeight(weight) || layer._mixer != this || !layer._alive) {
            return false;
        }
        if (layer._fade) {
            layer._fade->Cancel();
        }
        ApplyWeight(layer, weight);
        return true;
    }

    void ClipMixer::ApplyWeight(ClipLayer& layer, float weight) {
        layer._weight = weight;
        const WalkScope walk(*this);
        // By index: a write may start a layer, which adds to the lists of other layers, never to this one's
        for (size_t index = 0; index < layer._channels.size(); ++index) {
            layer._channels[index]->Recompute();
        }
    }

    bool ClipMixer::Fade(TweenManager& tweens, ClipLayer& layer, float weight, float seconds, EaseType ease, bool removeAtEnd) {
        if (!IsValidWeight(weight) || (removeAtEnd && weight != 0.0f) || layer._mixer != this || !layer._alive) {
            return false;
        }
        if (!std::isfinite(seconds) || seconds <= 0.0f) {
            SetWeight(layer, weight);
            if (removeAtEnd) {
                Remove(layer);
            }
            return true;
        }
        if (layer._fade) {
            layer._fade->Cancel();
        }
        // The setter points at the mixer and the layer: both outlive the tween, because Kill cancels it before a layer is dropped and the
        // destructor of the mixer kills every layer
        ClipLayer* const target = &layer;
        layer._fade = tweens.Start<float>(
            layer._weight, weight, {.duration = seconds, .ease = ease},
            // An easing that overshoots (Back, Elastic) must not make a weight the validation would refuse
            [this, target](const float& value) { ApplyWeight(*target, std::clamp(value, 0.0f, 1.0f)); },
            [this, target, removeAtEnd] {
                if (removeAtEnd) {
                    Remove(*target);
                }
            });
        return true;
    }

    bool ClipMixer::CrossFade(TweenManager& tweens, ClipLayer& incoming, float seconds, EaseType ease) {
        if (incoming._mixer != this || !incoming._alive) {
            return false;
        }
        // Inside a walk, so that a removal at once (no seconds) leaves the list alone until the loop is over
        const WalkScope walk(*this);
        const size_t count = _layers.size();
        for (size_t index = 0; index < count; ++index) {
            const IntrusivePtr<ClipLayer> other = _layers[index];
            if (other.Get() != &incoming && other->_alive) {
                Fade(tweens, *other, 0.0f, seconds, ease, true);
            }
        }
        Fade(tweens, incoming, 1.0f, seconds, ease);
        return true;
    }

    void ClipMixer::Remove(ClipLayer& layer) {
        if (layer._mixer != this || !layer._alive) {
            return;
        }
        const WalkScope walk(*this);
        Kill(layer);
        for (size_t index = 0; index < layer._channels.size(); ++index) {
            layer._channels[index]->Recompute();
        }
    }

    void ClipMixer::Clear() {
        const WalkScope walk(*this);
        // Only the layers there are now: a cancel callback may start one, which is the caller's
        const size_t count = _layers.size();
        for (size_t index = 0; index < count; ++index) {
            const IntrusivePtr<ClipLayer> layer = _layers[index];
            if (layer->_alive) {
                Kill(*layer);
            }
        }
    }

    void ClipMixer::Kill(ClipLayer& layer) {
        layer._alive = false;
        --_aliveLayers;
        _compactPending = true;
        if (layer._fade) {
            layer._fade->Cancel();
        }
        if (layer._handle) {
            layer._handle->Cancel();
        }
    }

    void ClipMixer::Compact() {
        // A destructor that runs here, or a callback it makes, finds the walk counter up and defers to the next round
        ++_walking;
        while (_compactPending) {
            _compactPending = false;
            for (const IntrusivePtr<ClipLayer>& layer : _layers) {
                if (!layer->_alive) {
                    layer->_channels.clear();
                    layer->_mixer = nullptr;
                }
            }
            for (const IntrusivePtr<ClipChannel>& channel : _channels) {
                channel->DropRemoved();
            }
            size_t kept = 0;
            for (size_t index = 0; index < _channels.size(); ++index) {
                if (!_channels[index]->IsEmpty() && kept++ != index) {
                    _channels[kept - 1] = std::move(_channels[index]);
                }
            }
            _channels.resize(kept);
            kept = 0;
            for (size_t index = 0; index < _layers.size(); ++index) {
                if (_layers[index]->_alive && kept++ != index) {
                    _layers[kept - 1] = std::move(_layers[index]);
                }
            }
            _layers.resize(kept);
        }
        --_walking;
    }

}  // namespace BECore
