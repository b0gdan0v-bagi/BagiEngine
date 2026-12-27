#include "SkeletonComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/SkeletonSpriteSystem.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/RunStateNotes.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/SceneEvents.h>
#include <Generated/SkeletonComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        constexpr float kHalf = 0.5f;

        constexpr StringView kTracksElement = "tracks";
        constexpr StringView kTrackElement = "track";
        constexpr StringView kTrackTime = "time";

        bool IsFiniteAndNotNegative(float value) {
            return std::isfinite(value) && value >= 0.0f;
        }

    }  // namespace

    void SkeletonComponent::OnAttached() {
        // The player is made at the first update: the transform and the rect of the node may be attached after this component
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &SkeletonComponent::OnUpdate>(this);
        CoreManager::GetFrameDemand().Request();
    }

    void SkeletonComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        if (node.FindTransform() == nullptr) {
            problems.Add(ContentSeverity::Error, {}, "the node has no TransformComponent, so the skeleton has no box to stand in and is not drawn");
        }
        for (const PoolString skin : _skins) {
            if (skin.Empty()) {
                problems.Add(ContentSeverity::Error, "skins", "a skin without a name selects nothing");
            }
        }
        if (!IsFiniteAndNotNegative(_speed)) {
            problems.Add(ContentSeverity::Error, "speed", "the speed must be a number from 0 up");
        }
        if (!IsFiniteAndNotNegative(_fade)) {
            problems.Add(ContentSeverity::Error, "fade", "the fade must be a number from 0 up");
        }
        for (size_t i = 0; i < _layers.size(); ++i) {
            const SkeletonLayer& layer = _layers[i];
            if (layer.name.Empty()) {
                problems.Add(ContentSeverity::Error, "layers", "a layer without a name cannot be played by code or named by an event");
            } else {
                for (size_t earlier = 0; earlier < i; ++earlier) {
                    if (_layers[earlier].name == layer.name) {
                        problems.Add(ContentSeverity::Error, "layers", "the layer '{}' is named twice: only the first can be played"_format(layer.name.ToStringView()));
                        break;
                    }
                }
            }
            if (!IsFiniteAndNotNegative(layer.weight)) {
                problems.Add(ContentSeverity::Error, "layers", "the weight of the layer '{}' must be a number from 0 up"_format(layer.name.ToStringView()));
            }
            if (!IsFiniteAndNotNegative(layer.speed)) {
                problems.Add(ContentSeverity::Error, "layers", "the speed of the layer '{}' must be a number from 0 up"_format(layer.name.ToStringView()));
            }
            for (const PoolString bone : layer.bones) {
                if (bone.Empty()) {
                    problems.Add(ContentSeverity::Error, "layers", "a bone without a name in the layer '{}' masks nothing"_format(layer.name.ToStringView()));
                }
            }
        }
    }

    void SkeletonComponent::OnDetached() {
        Unbind();
    }

    void SkeletonComponent::OnEnabledChanged() {
        if (IsEnabled()) {
            CoreManager::GetFrameDemand().Request();  // no update has run to ask while it slept
        }
    }

    void SkeletonComponent::OnPropertyWritten(StringView field) {
        MarkChanged();
        if (field == "skeleton" || (field.empty() && _skeleton != _boundSkeleton)) {
            Unbind();
            _hasFailed = false;
            if (TryGetScene() != nullptr) {
                Bind();
            }
            return;
        }
        // Without a player there is nothing to bring up to date: it is made from the fields
        if (!_player) {
            return;
        }
        if (field.empty() || field == "skins") {
            ApplySkins();
        }
        if (field == "skins") {
            return;
        }
        if (_player->GetTrackCount() != _layers.size() + 1) {
            MakePlayer();
            return;
        }
        Configure();
        ApplyClips(_fade, false);
    }

    bool SkeletonComponent::Play(PoolString clip, const SkeletonPlay& options, PoolString layer) {
        const Optional<uint32_t> track = RequireLayer(layer);
        if (!track) {
            return false;
        }
        if (!clip.Empty() && _resource && !_resource->GetData().FindClip(clip)) {
            ReportUnknown(SkeletonNameKind::Clip, clip);
            return false;
        }
        ForgetKeptTime(*track);
        if (*track == 0) {
            _clip = clip;
            _loop = options.loop;
            _speed = options.speed;
        } else {
            SkeletonLayer& played = _layers[*track - 1];
            played.clip = clip;
            played.loop = options.loop;
            played.speed = options.speed;
        }
        MarkChanged();
        if (_player && Bind()) {
            ApplyClip(*track, options.fade.value_or(_fade), options.restart);
        }
        return true;
    }

    bool SkeletonComponent::Stop(PoolString layer, Optional<float> fade) {
        const Optional<uint32_t> track = RequireLayer(layer);
        if (!track) {
            return false;
        }
        ForgetKeptTime(*track);
        (*track == 0 ? _clip : _layers[*track - 1].clip) = {};
        MarkChanged();
        if (_player && Bind()) {
            ApplyClip(*track, fade.value_or(_fade), false);
        }
        return true;
    }

    bool SkeletonComponent::SetLayerWeight(PoolString layer, float weight) {
        const Optional<uint32_t> track = RequireLayer(layer);
        if (!track || *track == 0) {
            return false;
        }
        // Kept inside the range of the field, so a save of the scene loads again without a finding
        float& stored = _layers[*track - 1].weight;
        stored = weight > 0.0f ? eastl::min(weight, 1.0f) : 0.0f;
        MarkChanged();
        if (_player && Bind()) {
            _player->SetTrackWeight(*track, stored);
        }
        return true;
    }

    bool SkeletonComponent::SetTime(float seconds, PoolString layer) {
        const Optional<uint32_t> track = RequireLayer(layer);
        if (!track || !_player || !Bind() || !_player->GetClip(*track)) {
            return false;
        }
        _player->SetTime(*track, seconds);
        MarkChanged();
        return true;
    }

    float SkeletonComponent::GetTime(PoolString layer) const {
        const Optional<uint32_t> track = FindLayer(layer);
        return track && _player && *track < _player->GetTrackCount() ? _player->GetTime(*track) : 0.0f;
    }

    bool SkeletonComponent::IsFinished(PoolString layer) const {
        const Optional<uint32_t> track = FindLayer(layer);
        return track && _player && *track < _player->GetTrackCount() && _player->IsFinished(*track);
    }

    void SkeletonComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& e) {
        if (!Bind()) {
            return;
        }
        if (!_hasWarnedNoTransform && GetNode().FindTransform() == nullptr) {
            _hasWarnedNoTransform = true;
            LOG_WARNING("[SkeletonComponent] Node '{}' has no TransformComponent, so the skeleton is not drawn", GetNode().GetName().ToStringView());
        }
        _system->Refresh();
        FrameDemand& demand = CoreManager::GetFrameDemand();
        // A held decorative loop keeps its picture, also in a frame that runs for another reason
        const bool isHeld = _frameClass == AnimationFrameClass::DecorativeLoop && demand.IsDecorativeHeld();
        bool isChanged = _isPoseStale;
        Span<const SkeletonPassedEvent> passed;
        if (e.deltaTime > 0.0f && !isHeld) {
            // Asked before the step: the one that ends a clip or a fade still moves the pose
            isChanged = isChanged || _player->IsMoving();
            passed = _player->Advance(e.deltaTime);
        }
        if (isChanged) {
            _isPoseStale = false;
            _player->Evaluate();
            _built.reset();
            WriteState();
        }
        // A need of one frame and no token: a skeleton of a scene that stops being active is not updated and must not keep the loop awake
        if (_player->IsMoving()) {
            demand.Need(_frameClass);
        }
        // Last: a handler may remove this component
        if (!passed.empty()) {
            EmitPassed(passed);
        }
    }

    void SkeletonComponent::OnDraw() {
        if (!_builder) {
            return;
        }
        const auto& renderer = CoreManager::GetRenderer();
        const Optional<NodeBox> box = FindNodeBox(GetNode());
        if (!renderer || !box || box->IsFlat()) {
            return;
        }
        const Vec2 size = box->GetSize();
        // Skinning costs every vertex, so a figure that stands still is drawn from the vertices it has
        const BuiltFrom from{.placement = box->GetBoxToScene() * Affine2D::Translation({size.x * kHalf, size.y}), .bindCount = _sprites->GetBindCount()};
        if (_built != from) {
            _builder->Build(*_pose, from.placement);
            _built = from;
            ++_buildCount;
        }
        _builder->Draw(*renderer);
    }

    void SkeletonComponent::CollectAssets(Vector<PoolString>& assets) const {
        assets.push_back(_skeleton);
    }

    bool SkeletonComponent::Bind() {
        if (_player) {
            // Code may change the list of layers past OnPropertyWritten(), and a player only gains tracks
            if (_player->GetTrackCount() != _layers.size() + 1) {
                MakePlayer();
            }
            return true;
        }
        if (_hasFailed) {
            return false;
        }
        _boundSkeleton = _skeleton;
        if (_skeleton.Empty()) {
            return false;
        }
        const ResourceHandle<SkeletonResource> loaded = CoreManager::GetResourceManager().Load<SkeletonResource>(_skeleton.ToStringView());
        if (!loaded || loaded->GetState() != ResourceState::Loaded) {
            _hasFailed = true;  // the loader said why
            return false;
        }
        _resource = loaded.GetPtr();
        _reported.clear();
        const SkeletonData& data = _resource->GetData();
        _system = &GetScene().GetOrMakeSystem<SkeletonSpriteSystem>();
        SkeletonSpriteSet& sprites = _system->Acquire(_resource);
        _sprites = &sprites;
        _pose.emplace(data);
        _builder.emplace(data, sprites);
        ApplySkins();
        MakePlayer();
        SeekKeptTimes();
        return true;
    }

    void SkeletonComponent::SaveRunState(ISerializer& serializer, RunStateNotes& notes) {
        if (_player && _player->IsFading()) {
            notes.CannotSave("the cross-fade of a skeleton track", "a load puts each track on its clip and fades no further");
        }
        // Before the first update there is no player and the times of a load still wait
        size_t count = _player ? _player->GetTrackCount() : _keptTimes.size();
        if (count == 0 || !serializer.BeginArray(kTracksElement, kTrackElement, count)) {
            return;
        }
        for (uint32_t track = 0; track < count; ++track) {
            if (serializer.BeginArrayElement()) {
                serializer.WriteAttribute(kTrackTime, _player ? _player->GetTime(track) : _keptTimes[track]);
                serializer.EndArrayElement();
            }
        }
        serializer.EndArray();
    }

    bool SkeletonComponent::ReadRunState(IDeserializer& deserializer) {
        size_t count = 0;
        if (!deserializer.BeginArray(kTracksElement, kTrackElement, count)) {
            return false;
        }
        bool valid = true;
        _keptTimes.clear();
        _keptTimes.reserve(count);
        for (size_t index = 0; valid && index < count && deserializer.BeginArrayElement(); ++index) {
            float time = 0.0f;
            valid = deserializer.ReadAttribute(kTrackTime, time) && IsFiniteAndNotNegative(time);
            _keptTimes.push_back(time);
            deserializer.EndArrayElement();
        }
        deserializer.EndArray();
        return valid;
    }

    void SkeletonComponent::ApplyRunState(const IComponent& dumped) {
        _keptTimes = static_cast<const SkeletonComponent&>(dumped)._keptTimes;
        // A write of the load may have made the player already
        if (_player) {
            SeekKeptTimes();
        }
    }

    void SkeletonComponent::SeekKeptTimes() {
        const uint32_t count = eastl::min(static_cast<uint32_t>(_keptTimes.size()), _player->GetTrackCount());
        for (uint32_t track = 0; track < count; ++track) {
            // At 0 the track has not stepped, and SetTime() would take an event at the very start for passed
            if (_keptTimes[track] > 0.0f) {
                _player->SetTime(track, _keptTimes[track]);
            }
        }
        _keptTimes.clear();
        MarkChanged();
    }

    void SkeletonComponent::ForgetKeptTime(uint32_t track) {
        if (track < _keptTimes.size()) {
            _keptTimes[track] = 0.0f;
        }
    }

    void SkeletonComponent::MakePlayer() {
        _player.emplace(*_pose);
        for (size_t i = 0; i < _layers.size(); ++i) {
            _player->AddTrack();
        }
        _state.resize(_player->GetTrackCount());
        Configure();
        ApplyClips(0.0f, false);
        MarkChanged();
    }

    void SkeletonComponent::Configure() {
        const SkeletonData& data = _resource->GetData();
        for (uint32_t i = 0; i < _layers.size(); ++i) {
            const SkeletonLayer& layer = _layers[i];
            for (const PoolString bone : layer.bones) {
                if (!data.FindBone(bone)) {
                    ReportUnknown(SkeletonNameKind::Bone, bone);
                }
            }
            _player->SetTrackMask(i + 1, {layer.bones.data(), layer.bones.size()});
            _player->SetTrackWeight(i + 1, layer.weight);
        }
    }

    void SkeletonComponent::Unbind() {
        _builder.reset();
        _built.reset();
        _sprites = nullptr;
        _player.reset();
        _pose.reset();
        if (_system != nullptr && _resource) {
            _system->Release(*_resource);
        }
        _system = nullptr;
        _resource.Reset();
        _state.clear();
    }

    void SkeletonComponent::ApplyClip(uint32_t track, float fade, bool restart) {
        const SkeletonLayer* const authored = track > 0 ? &_layers[track - 1] : nullptr;
        const PoolString name = authored != nullptr ? authored->clip : _clip;
        if (name.Empty()) {
            _player->Stop(track, fade);
            return;
        }
        const Optional<uint32_t> clip = _resource->GetData().FindClip(name);
        if (!clip) {
            ReportUnknown(SkeletonNameKind::Clip, name);
            return;
        }
        _player->Play(track, {.clip = *clip, .loop = authored != nullptr ? authored->loop : _loop, .speed = authored != nullptr ? authored->speed : _speed, .fade = fade, .restart = restart});
    }

    void SkeletonComponent::ApplyClips(float fade, bool restart) {
        for (uint32_t track = 0; track < _player->GetTrackCount(); ++track) {
            ApplyClip(track, fade, restart);
        }
    }

    Optional<uint32_t> SkeletonComponent::FindLayer(PoolString name) const {
        if (name.Empty()) {
            return 0u;
        }
        for (uint32_t i = 0; i < _layers.size(); ++i) {
            if (_layers[i].name == name) {
                return i + 1;
            }
        }
        return std::nullopt;
    }

    Optional<uint32_t> SkeletonComponent::RequireLayer(PoolString name) {
        const Optional<uint32_t> layer = FindLayer(name);
        if (!layer) {
            ReportUnknown(SkeletonNameKind::Layer, name);
        }
        return layer;
    }

    void SkeletonComponent::ApplySkins() {
        _skinIndices.clear();
        for (const PoolString name : _skins) {
            if (const Optional<uint32_t> skin = _resource->GetData().FindSkin(name)) {
                _skinIndices.push_back(*skin);
            } else {
                ReportUnknown(SkeletonNameKind::Skin, name);
            }
        }
        _builder->SetSkins({_skinIndices.data(), _skinIndices.size()});
        _built.reset();
    }

    void SkeletonComponent::WriteState() {
        for (uint32_t track = 0; track < _state.size(); ++track) {
            SkeletonTrackState& state = _state[track];
            const Optional<uint32_t> clip = _player->GetClip(track);
            state.track = track > 0 ? _layers[track - 1].name : PoolString{};
            state.clip = clip ? _resource->GetData().clips[*clip].name : PoolString{};
            state.time = _player->GetTime(track);
            state.finished = _player->IsFinished(track);
        }
    }

    void SkeletonComponent::EmitPassed(Span<const SkeletonPassedEvent> passed) {
        const IntrusivePtr<SkeletonComponent> self(this);
        const IntrusivePtr<SceneNode> node(&GetNode());
        const SkeletonData& data = _resource->GetData();
        // All of them first: a handler may swap the skeleton or edit the layers the names come from
        _emitting.clear();
        for (const SkeletonPassedEvent& event : passed) {
            const SkeletonClip& clip = data.clips[event.clip];
            const SkeletonClipEvent& authored = clip.events[event.eventIndex];
            _emitting.emplace_back(*node, event.name, clip.name, event.track > 0 ? _layers[event.track - 1].name : PoolString{}, authored.intValue, authored.floatValue, authored.stringValue);
        }
        for (const SkeletonEvents::SkeletonClipEventFired& event : _emitting) {
            // A handler took the component or its node out of the scene: what is left of the step is nobody's
            if (TryGetNode() != node.Get() || node->TryGetScene() == nullptr) {
                break;
            }
            SkeletonEvents::SkeletonClipEventFired::Emit(event);
        }
    }

    void SkeletonComponent::ReportUnknown(SkeletonNameKind kind, PoolString name) {
        for (const Unknown& known : _reported) {
            if (known.kind == kind && known.name == name) {
                return;
            }
        }
        _reported.push_back({.kind = kind, .name = name});
        const SceneNode* const node = TryGetNode();
        LOG_ERROR("[SkeletonComponent] Node '{}': the skeleton has no {} named '{}'", node != nullptr ? node->GetName().ToStringView() : StringView{}, EnumUtils<SkeletonNameKind>::ToString(kind),
                  name.ToStringView());
    }

    void SkeletonComponent::MarkChanged() {
        _isPoseStale = true;
        CoreManager::GetFrameDemand().Request();
    }

}  // namespace BECore
