#include "AnimationPlayerComponent.h"

#include <BECore/Animation/TweenManager.h>
#include <BECore/Clips/ClipLibrary.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneNode.h>
#include <Generated/AnimationPlayerComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kClipNameField = "clipName";
        constexpr StringView kClipField = "clip";
        constexpr StringView kSpeedField = "speed";
        constexpr StringView kEmbeddedName = "<embedded>";

        bool IsValidSpeed(float speed) {
            return speed >= AnimationPlayerComponent::kMinSpeed && speed <= AnimationPlayerComponent::kMaxSpeed;
        }

        String Joined(const Vector<String>& messages) {
            String text;
            for (const String& message : messages) {
                text += text.empty() ? "" : "; ";
                text += message;
            }
            return text;
        }

        /// One problem per fault of @p clip below @p node, under @p field
        void ReportFaults(const SceneNode& node, const AnimationClip& clip, StringView field, ComponentProblems& problems) {
            for (const ClipTrackFault& fault : CheckClip(node, clip)) {
                // Past the limit the track is cut when the clip plays, so what it says is of no use
                if (fault.track < ClipLimits::kMaxTracks) {
                    problems.Add(ContentSeverity::Error, field, "track {} ('{}'): {}"_format(fault.track, fault.path, fault.reason));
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
        _play.Reset();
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
            if (const IntrusivePtr<TweenHandle>& handle = _play.Get(); handle && !handle->IsFinished()) {
                // A value the field's range refused never gets here; one that a write without the check left is not applied
                handle->SetSpeed(_speed);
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
        if (_clip.tracks.empty()) {
            problems.Add(ContentSeverity::Warning, kClipField, "the component has neither a clipName nor a clip with tracks: it plays nothing");
            return;
        }
        if (_clip.tracks.size() > ClipLimits::kMaxTracks) {
            problems.Add(ContentSeverity::Error, kClipField, "the clip has {} tracks, at most {} play: the rest are cut"_format(_clip.tracks.size(), ClipLimits::kMaxTracks));
        }
        ReportFaults(node, _clip, kClipField, problems);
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
        } else if (!_clip.tracks.empty()) {
            _resolved = _clip.Sanitized();
        } else {
            LOG_ERROR("AnimationPlayerComponent of node '{}' has neither a clipName nor a clip with tracks", GetNode().GetName().ToStringView());
            return nullptr;
        }
        return &*_resolved;
    }

    bool AnimationPlayerComponent::Play() {
        if (TryGetNode() == nullptr) {
            return false;
        }
        const AnimationClip* clip = ResolveClip();
        if (clip == nullptr) {
            return false;
        }
        _play.Reset(PlayClip(CoreManager::GetTweens(), GetNode(), *clip, {.name = _clipName.Empty() ? kEmbeddedName : _clipName.ToStringView()}));
        if (const IntrusivePtr<TweenHandle>& handle = _play.Get(); handle && IsValidSpeed(_speed)) {
            handle->SetSpeed(_speed);
        }
        return true;
    }

    void AnimationPlayerComponent::Stop() {
        _play.Reset();
    }

    bool AnimationPlayerComponent::Seek(float seconds) {
        return IsPlaying() && _play.Get()->Seek(seconds);
    }

    bool AnimationPlayerComponent::SetSpeed(float speed) {
        if (!IsValidSpeed(speed)) {
            return false;
        }
        _speed = speed;
        OnPropertyWritten(kSpeedField);
        return true;
    }

    float AnimationPlayerComponent::GetTime() const {
        const IntrusivePtr<TweenHandle>& handle = _play.Get();
        return handle ? handle->GetTime() : 0.0f;
    }

    bool AnimationPlayerComponent::IsPlaying() const {
        const IntrusivePtr<TweenHandle>& handle = _play.Get();
        return handle && !handle->IsFinished();
    }

}  // namespace BECore
