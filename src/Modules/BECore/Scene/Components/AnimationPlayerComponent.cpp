#include "AnimationPlayerComponent.h"

#include <BECore/Animation/TweenManager.h>
#include <BECore/Clips/ClipLibrary.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/RunStateNotes.h>
#include <BECore/Scene/SceneNode.h>
#include <Generated/AnimationPlayerComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kClipNameField = "clipName";
        constexpr StringView kClipField = "clip";
        constexpr StringView kSpeedField = "speed";
        constexpr StringView kEmbeddedName = "<embedded>";

        constexpr StringView kLayersElement = "layers";
        constexpr StringView kLayerElement = "layer";
        constexpr StringView kLayerName = "name";
        constexpr StringView kLayerWeight = "weight";
        constexpr StringView kLayerTime = "time";
        constexpr StringView kLayerPrimary = "primary";
        /// The time of a looping clip has no end and a seek walks every turn up to it, so a run state holds no more than a day
        constexpr float kMaxKeptSeconds = 86400.0f;

        bool IsValidWeight(float weight) {
            return std::isfinite(weight) && weight >= 0.0f && weight <= 1.0f;
        }

        String Joined(const Vector<String>& messages) {
            String text;
            for (const String& message : messages) {
                text += text.empty() ? "" : "; ";
                text += message;
            }
            return text;
        }

        /// A clip with a track, an event or a sub-track plays something; one with none of them plays nothing
        bool HasContent(const AnimationClip& clip) {
            return !clip.tracks.empty() || !clip.events.empty() || !clip.subTracks.empty();
        }

        /// One problem per fault of @p clip below @p node, under @p field. A fault of a nested clip says which clip it is in
        void ReportFaults(const SceneNode& node, const AnimationClip& clip, StringView field, ComponentProblems& problems) {
            for (const ClipTrackFault& fault : CheckClip(node, clip)) {
                const String where = fault.clip.empty() ? String() : " of clip '{}'"_format(fault.clip);
                if (fault.subTrack != ClipTrackFault::kNone) {
                    // Past the limit the sub-track is cut when the clip plays, so what it says is of no use
                    if (!fault.clip.empty() || fault.subTrack < ClipLimits::kMaxSubTracks) {
                        problems.Add(ContentSeverity::Error, field, "sub-track {} ('{}'){}: {}"_format(fault.subTrack, fault.path, where, fault.reason));
                    }
                } else if (!fault.clip.empty() || fault.track < ClipLimits::kMaxTracks) {
                    problems.Add(ContentSeverity::Error, field, "track {} ('{}'){}: {}"_format(fault.track, fault.path, where, fault.reason));
                }
            }
        }

    }  // namespace

    void AnimationPlayerComponent::OnAttached() {
        if (_playOnStart && IsEnabled()) {
            Play();
        }
    }

    void AnimationPlayerComponent::OnDetached() {
        Stop();
    }

    void AnimationPlayerComponent::OnEnabledChanged() {
        if (!IsEnabled()) {
            Stop();
        }
    }

    void AnimationPlayerComponent::OnPropertyWritten(StringView field) {
        const bool any = field.empty();
        if (any || field == kClipNameField || field == kClipField) {
            _resolved.reset();
        }
        if (any || field == kSpeedField) {
            // A value the field's range refused never gets here; one that a write without the check left is not applied
            if (ClipLimits::IsValidSubTrackSpeed(_speed)) {
                for (const NamedLayer& entry : _layers) {
                    if (const IntrusivePtr<TweenHandle>& handle = entry.layer->GetHandle(); entry.layer->IsAlive() && handle && !handle->IsFinished()) {
                        handle->SetSpeed(_speed);
                    }
                }
            }
        }
    }

    void AnimationPlayerComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        if (!_clipName.Empty()) {
            const auto loaded = ReadClipConfig(CoreManager::GetConfigManager(), _clipName.ToStringView());
            if (!loaded.has_value()) {
                for (const String& message : loaded.error()) {
                    problems.Add(ContentSeverity::Error, kClipNameField, message);
                }
                return;
            }
            ReportFaults(node, *loaded, kClipNameField, problems);
            return;
        }
        if (!HasContent(_clip)) {
            problems.Add(ContentSeverity::Warning, kClipField, "the component has neither a clipName nor a clip with tracks, events or sub-tracks: it plays nothing");
            return;
        }
        if (_clip.tracks.size() > ClipLimits::kMaxTracks) {
            problems.Add(ContentSeverity::Error, kClipField, "the clip has {} tracks, at most {} play: the rest are cut"_format(_clip.tracks.size(), ClipLimits::kMaxTracks));
        }
        if (_clip.events.size() > ClipLimits::kMaxEvents) {
            problems.Add(ContentSeverity::Error, kClipField, "the clip has {} events, at most {} play: the rest are cut"_format(_clip.events.size(), ClipLimits::kMaxEvents));
        }
        if (_clip.subTracks.size() > ClipLimits::kMaxSubTracks) {
            problems.Add(ContentSeverity::Error, kClipField, "the clip has {} sub-tracks, at most {} play: the rest are cut"_format(_clip.subTracks.size(), ClipLimits::kMaxSubTracks));
        }
        ReportFaults(node, _clip, kClipField, problems);
    }

    void AnimationPlayerComponent::SaveRunState(ISerializer& serializer, RunStateNotes& notes) {
        ForgetRemovedLayers();
        size_t running = 0;
        bool fading = false;
        // Written with no layer too: a load then stops what `playOnStart` started
        size_t count = _layers.size();
        if (serializer.BeginArray(kLayersElement, kLayerElement, count)) {
            for (const NamedLayer& entry : _layers) {
                const IntrusivePtr<TweenHandle>& handle = entry.layer->GetHandle();
                running += handle && !handle->IsFinished() ? 1 : 0;
                fading = fading || entry.layer->IsFading();
                if (serializer.BeginArrayElement()) {
                    serializer.WriteAttribute(kLayerName, entry.name);
                    serializer.WriteAttribute(kLayerWeight, entry.layer->GetWeight());
                    serializer.WriteAttribute(kLayerTime, handle ? eastl::min(handle->GetTime(), kMaxKeptSeconds) : 0.0f);
                    serializer.WriteAttribute(kLayerPrimary, entry.layer == _primary);
                    serializer.EndArrayElement();
                }
            }
            serializer.EndArray();
        }
        notes.RestartsTweens(running);
        if (fading) {
            notes.CannotSave("the weight fade of a clip layer", "a load gives each layer the weight it had and fades no further");
        }
    }

    bool AnimationPlayerComponent::ReadRunState(IDeserializer& deserializer) {
        size_t count = 0;
        if (!deserializer.BeginArray(kLayersElement, kLayerElement, count)) {
            return false;
        }
        bool valid = count <= ClipMixer::kMaxLayers;
        bool hasPrimary = false;
        _keptLayers.clear();
        for (size_t index = 0; valid && index < count && deserializer.BeginArrayElement(); ++index) {
            KeptLayer layer;
            valid = deserializer.ReadAttribute(kLayerName, layer.name) && deserializer.ReadAttribute(kLayerWeight, layer.weight) && deserializer.ReadAttribute(kLayerTime, layer.time) &&
                    deserializer.ReadAttribute(kLayerPrimary, layer.primary) && IsValidWeight(layer.weight) && layer.time >= 0.0f && layer.time <= kMaxKeptSeconds && !(hasPrimary && layer.primary) &&
                    eastl::none_of(_keptLayers.begin(), _keptLayers.end(), [&layer](const KeptLayer& kept) { return kept.name == layer.name; });
            hasPrimary = hasPrimary || layer.primary;
            _keptLayers.push_back(layer);
            deserializer.EndArrayElement();
        }
        deserializer.EndArray();
        return valid;
    }

    void AnimationPlayerComponent::ApplyRunState(const IComponent& dumped) {
        Stop();
        if (!IsEnabled()) {
            return;
        }
        for (const KeptLayer& kept : static_cast<const AnimationPlayerComponent&>(dumped)._keptLayers) {
            IntrusivePtr<ClipLayer> layer = StartLayer(kept.name, kept.weight);
            if (!layer) {
                continue;
            }
            // At 0 nothing was sampled yet, and a seek would give the layer a sample
            if (const IntrusivePtr<TweenHandle>& handle = layer->GetHandle(); handle && kept.time > 0.0f) {
                handle->Seek(kept.time);
            }
            if (kept.primary) {
                _primary = std::move(layer);
            }
        }
    }

    const AnimationClip* AnimationPlayerComponent::ResolveClip() {
        if (_resolved) {
            return &*_resolved;
        }
        if (!_clipName.Empty()) {
            auto loaded = ReadClipConfig(CoreManager::GetConfigManager(), _clipName.ToStringView());
            if (!loaded.has_value()) {
                LOG_ERROR("AnimationPlayerComponent of node '{}': the clip '{}' cannot be read: {}", GetNode().GetName().ToStringView(), _clipName.ToStringView(), Joined(loaded.error()));
                return nullptr;
            }
            _resolved = std::move(*loaded);
        } else if (HasContent(_clip)) {
            _resolved = _clip.Sanitized();
        } else {
            LOG_ERROR("AnimationPlayerComponent of node '{}' has neither a clipName nor a clip with tracks, events or sub-tracks", GetNode().GetName().ToStringView());
            return nullptr;
        }
        return &*_resolved;
    }

    ClipLayer* AnimationPlayerComponent::FindLayer(PoolString name) const {
        for (const NamedLayer& entry : _layers) {
            if (entry.name == name && entry.layer->IsAlive()) {
                return entry.layer.Get();
            }
        }
        return nullptr;
    }

    TweenHandle* AnimationPlayerComponent::PrimaryHandle() const {
        return _primary && _primary->IsAlive() ? _primary->GetHandle().Get() : nullptr;
    }

    void AnimationPlayerComponent::ForgetRemovedLayers() {
        for (size_t index = 0; index < _layers.size();) {
            if (_layers[index].layer->IsAlive()) {
                ++index;
            } else {
                _layers.erase(_layers.begin() + index);
            }
        }
    }

    IntrusivePtr<ClipLayer> AnimationPlayerComponent::StartLayer(PoolString name, float weight) {
        if (TryGetNode() == nullptr) {
            return {};
        }
        if (!IsValidWeight(weight)) {
            LOG_ERROR("AnimationPlayerComponent of node '{}': the weight {} of the layer '{}' is not in 0..1", GetNode().GetName().ToStringView(), weight, name.ToStringView());
            return {};
        }
        // A named clip is read at each call (the config manager keeps the document, so it is cheap and a file changed on disk is seen);
        // the component's own clip is the cached one
        Optional<AnimationClip> named;
        const AnimationClip* clip = nullptr;
        if (name.Empty()) {
            clip = ResolveClip();
        } else {
            auto loaded = ReadClipConfig(CoreManager::GetConfigManager(), name.ToStringView());
            if (loaded.has_value()) {
                named = std::move(*loaded);
                clip = &*named;
            } else {
                LOG_ERROR("AnimationPlayerComponent of node '{}': the clip '{}' cannot be read: {}", GetNode().GetName().ToStringView(), name.ToStringView(), Joined(loaded.error()));
            }
        }
        if (clip == nullptr) {
            return {};
        }

        if (!_mixer) {
            _mixer = New<ClipMixer>();
            _layers.reserve(ClipMixer::kMaxLayers);
        }
        ForgetRemovedLayers();
        ClipLayer* replaced = FindLayer(name);
        if (_mixer->GetLayerCount() - (replaced != nullptr ? 1 : 0) >= ClipMixer::kMaxLayers) {
            LOG_ERROR("AnimationPlayerComponent of node '{}': the layer '{}' is refused, the mixer holds {} layers already", GetNode().GetName().ToStringView(), name.ToStringView(),
                      ClipMixer::kMaxLayers);
            return {};
        }
        if (replaced != nullptr) {
            _mixer->Remove(*replaced);
            ForgetRemovedLayers();
        }

        const StringView clipName = !name.Empty() ? name.ToStringView() : _clipName.Empty() ? kEmbeddedName : _clipName.ToStringView();
        IntrusivePtr<ClipLayer> layer = _mixer->Play(CoreManager::GetTweens(), GetNode(), *clip, {.name = clipName}, weight);
        if (!layer) {
            return {};
        }
        if (const IntrusivePtr<TweenHandle>& handle = layer->GetHandle(); handle && ClipLimits::IsValidSubTrackSpeed(_speed)) {
            handle->SetSpeed(_speed);
        }
        _layers.push_back({name, layer});
        return layer;
    }

    bool AnimationPlayerComponent::Play() {
        IntrusivePtr<ClipLayer> layer = StartLayer(PoolString(), 1.0f);
        if (!layer) {
            return false;
        }
        _primary = std::move(layer);
        return true;
    }

    void AnimationPlayerComponent::Stop() {
        if (_mixer) {
            // The pointer stays: the layers' setters hold components that may hold this one, and only `Clear()` frees them
            _mixer->Clear();
        }
        _layers.clear();
        _primary.Reset();
    }

    bool AnimationPlayerComponent::Seek(float seconds) {
        TweenHandle* handle = PrimaryHandle();
        return handle != nullptr && !handle->IsFinished() && handle->Seek(seconds);
    }

    bool AnimationPlayerComponent::SetSpeed(float speed) {
        if (!ClipLimits::IsValidSubTrackSpeed(speed)) {
            return false;
        }
        _speed = speed;
        OnPropertyWritten(kSpeedField);
        return true;
    }

    float AnimationPlayerComponent::GetTime() const {
        const TweenHandle* handle = PrimaryHandle();
        return handle != nullptr ? handle->GetTime() : 0.0f;
    }

    bool AnimationPlayerComponent::IsPlaying() const {
        for (const NamedLayer& entry : _layers) {
            const IntrusivePtr<TweenHandle>& handle = entry.layer->GetHandle();
            if (entry.layer->IsAlive() && handle && !handle->IsFinished()) {
                return true;
            }
        }
        return false;
    }

    bool AnimationPlayerComponent::PlayLayer(PoolString name, float weight) {
        return StartLayer(name, weight) != nullptr;
    }

    bool AnimationPlayerComponent::SetLayerWeight(PoolString name, float weight) {
        ClipLayer* layer = FindLayer(name);
        return layer != nullptr && _mixer->SetWeight(*layer, weight);
    }

    bool AnimationPlayerComponent::FadeLayer(PoolString name, float weight, float seconds) {
        ClipLayer* layer = FindLayer(name);
        return layer != nullptr && _mixer->Fade(CoreManager::GetTweens(), *layer, weight, seconds);
    }

    bool AnimationPlayerComponent::StopLayer(PoolString name) {
        ClipLayer* layer = FindLayer(name);
        if (layer == nullptr) {
            return false;
        }
        _mixer->Remove(*layer);
        ForgetRemovedLayers();
        return true;
    }

    float AnimationPlayerComponent::GetLayerWeight(PoolString name) const {
        const ClipLayer* layer = FindLayer(name);
        return layer != nullptr ? layer->GetWeight() : 0.0f;
    }

    bool AnimationPlayerComponent::CrossFade(PoolString name, float seconds) {
        IntrusivePtr<ClipLayer> incoming = StartLayer(name, 0.0f);
        if (!incoming) {
            return false;
        }
        _primary = incoming;
        return _mixer->CrossFade(CoreManager::GetTweens(), *incoming, seconds);
    }

}  // namespace BECore
