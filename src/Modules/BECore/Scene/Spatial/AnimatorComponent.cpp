#include "AnimatorComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/NumberUtils.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/RunStateNotes.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/SceneEvents.h>
#include <Generated/AnimatorComponent.gen.hpp>

namespace BECore {

    void AnimatorComponent::OnAttached() {
        // The player is made at the first update: the renderer of the node may be attached after this component
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &AnimatorComponent::OnUpdate>(this);
        CoreManager::GetFrameDemand().Request();
    }

    void AnimatorComponent::OnDetached() {
        Unbind();
    }

    void AnimatorComponent::OnPropertyWritten(StringView /*field*/) {
        MarkChanged();
        // Without a player there is nothing to bring up to date: it is made from the fields
        if (!_player || Bind() == nullptr) {
            return;
        }
        Configure();
        for (uint32_t layer = 0; layer < _player->GetLayerCount(); ++layer) {
            ApplyClip(layer, _fade, false);
        }
    }

    void AnimatorComponent::OnEnabledChanged() {
        if (IsEnabled()) {
            CoreManager::GetFrameDemand().Request();  // no update has run to ask while it slept
        }
    }

    void AnimatorComponent::SaveRunState(ISerializer& serializer, RunStateNotes& notes) {
        if (_player && _player->IsFading()) {
            notes.CannotSave("the cross-fade of an animator layer", "a load puts each layer on its clip and fades no further");
        }
        _keptTimes.Save(serializer, _player ? _player->GetLayerCount() : 0, [this](uint32_t layer) { return _player->GetTime(layer); });
    }

    bool AnimatorComponent::ReadRunState(IDeserializer& deserializer) {
        return _keptTimes.Read(deserializer);
    }

    void AnimatorComponent::ApplyRunState(const IComponent& dumped) {
        _keptTimes = static_cast<const AnimatorComponent&>(dumped)._keptTimes;
        // Without a player the times wait for the update that makes one. Through Bind(), so a player of a model the node no longer shows is made
        // anew before the seek
        if (_player) {
            Bind();
        }
    }

    void AnimatorComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        for (size_t i = 0; i < _events.size(); ++i) {
            const AnimatorEvent& event = _events[i];
            if (event.event.Empty()) {
                problems.Add(ContentSeverity::Error, "events", "an event without a name is never sent");
            }
            if (!IsFiniteAndNotNegative(event.time)) {
                problems.Add(ContentSeverity::Error, "events", "the time of the event '{}' must be a number from 0 up"_format(event.event.ToStringView()));
            }
        }
        ReportAnimationProblems(problems, _speed, _fade, _layers, &AnimatorLayer::joints, "joint");
    }

    bool AnimatorComponent::Play(PoolString clip, const AnimatorPlay& options, PoolString layer) {
        const Optional<uint32_t> index = RequireLayer(layer);
        if (!index) {
            return false;
        }
        const IntrusivePtr<ModelRendererComponent> renderer = FindRenderer();
        if (!clip.Empty() && renderer && renderer->GetModel() && !FindClip(renderer->GetModel()->GetData(), clip)) {
            ReportUnknown(AnimatorNameKind::Clip, clip);
            return false;
        }
        _keptTimes.Forget(*index);
        const LayerClip played = ClipOf(*index);
        played.clip = clip;
        played.loop = options.loop;
        played.speed = options.speed;
        MarkChanged();
        if (_player && Bind() != nullptr) {
            ApplyClip(*index, options.fade.value_or(_fade), options.restart);
        }
        return true;
    }

    bool AnimatorComponent::Stop(PoolString layer, Optional<float> fade) {
        const Optional<uint32_t> index = RequireLayer(layer);
        if (!index) {
            return false;
        }
        _keptTimes.Forget(*index);
        ClipOf(*index).clip = {};
        MarkChanged();
        if (_player && Bind() != nullptr) {
            ApplyClip(*index, fade.value_or(_fade), false);
        }
        return true;
    }

    bool AnimatorComponent::SetLayerWeight(PoolString layer, float weight) {
        const Optional<uint32_t> index = RequireLayer(layer);
        if (!index || *index == 0) {
            return false;
        }
        float& stored = _layers[*index - 1].weight;
        stored = ClampLayerWeight(weight);
        MarkChanged();
        if (_player && Bind() != nullptr) {
            _player->SetLayerWeight(*index, stored);
        }
        return true;
    }

    bool AnimatorComponent::SetTime(float seconds, PoolString layer) {
        const Optional<uint32_t> index = RequireLayer(layer);
        ModelAnimator* const player = index ? Bind() : nullptr;
        if (player == nullptr || !player->GetClip(*index)) {
            return false;
        }
        player->SetTime(*index, seconds);
        MarkChanged();
        return true;
    }

    float AnimatorComponent::GetTime(PoolString layer) const {
        const Optional<uint32_t> index = FindLayer(layer);
        return index && _player && *index < _player->GetLayerCount() ? _player->GetTime(*index) : 0.0f;
    }

    bool AnimatorComponent::IsFinished(PoolString layer) const {
        const Optional<uint32_t> index = FindLayer(layer);
        return index && _player && *index < _player->GetLayerCount() && _player->IsFinished(*index);
    }

    void AnimatorComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& e) {
        ModelAnimator* const player = Bind();
        if (player == nullptr) {
            if (!_hasWarnedNoRenderer && !FindRenderer()) {
                _hasWarnedNoRenderer = true;
                LOG_WARNING("[AnimatorComponent] Node '{}' has no ModelRendererComponent to animate", GetNode().GetName().ToStringView());
            }
            return;
        }
        FrameDemand& demand = CoreManager::GetFrameDemand();
        Vec3 walked;
        _passed.clear();
        // A held decorative loop keeps its picture, also in a frame that runs for another reason
        const bool isHeld = _frameClass == AnimationFrameClass::DecorativeLoop && demand.IsDecorativeHeld();
        if (e.deltaTime > 0.0f && !isHeld) {
            // Asked before the step: the one that ends a clip or a fade still moves the pose
            _isPoseStale = _isPoseStale || player->IsMoving();
            walked = player->Advance(e.deltaTime, &_passed);
        }
        if (_isPoseStale) {
            _isPoseStale = false;
            player->Evaluate(_pose);
            _renderer->SetPose(_pose);
        }
        // A need of one frame and no token: an animator of a scene that stops being active is not updated and must not keep the loop awake
        if (player->IsMoving()) {
            demand.Need(_frameClass);
        }
        if (walked != Vec3{}) {
            Walk(walked);
        }
        // Last: a handler may remove this component
        if (!_passed.empty()) {
            EmitPassed();
        }
    }

    IntrusivePtr<ModelRendererComponent> AnimatorComponent::FindRenderer() const {
        const SceneNode* const node = TryGetNode();
        return node != nullptr ? node->GetComponent<ModelRendererComponent>() : IntrusivePtr<ModelRendererComponent>{};
    }

    ModelAnimator* AnimatorComponent::Bind() {
        IntrusivePtr<ModelRendererComponent> renderer = FindRenderer();
        if (!renderer || !renderer->GetModel()) {
            Unbind();
            return nullptr;
        }
        if (renderer != _renderer || renderer->GetLoadCount() != _loadCount) {
            _loadCount = renderer->GetLoadCount();
            _isPoseStale = true;
            if (renderer->GetModel() != _resource) {
                Unbind();
                _resource = renderer->GetModel();
                _reported.Clear();
                Build();
            }
            _renderer = std::move(renderer);
        }
        // Code may change the list of layers past OnPropertyWritten(), and a player only gains them
        if (_player->GetLayerCount() != _layers.size() + 1) {
            _isPoseStale = true;
            Build();
        }
        SeekKeptTimes();
        return &*_player;
    }

    void AnimatorComponent::SeekKeptTimes() {
        if (_keptTimes.Seek(_player->GetLayerCount(), [this](uint32_t layer, float time) { _player->SetTime(layer, time); })) {
            MarkChanged();
        }
    }

    void AnimatorComponent::Unbind() {
        _player.reset();
        _resource.Reset();
        _renderer.Reset();
    }

    void AnimatorComponent::Build() {
        _player.emplace(_resource->GetData());
        _configuredEvents.clear();
        Configure();
        for (uint32_t layer = 0; layer < _player->GetLayerCount(); ++layer) {
            ApplyClip(layer, 0.0f, false);
        }
    }

    void AnimatorComponent::Configure() {
        const ModelData& model = _resource->GetData();
        while (_player->GetLayerCount() <= _layers.size()) {
            _player->AddLayer();
        }
        for (uint32_t i = 0; i < _layers.size(); ++i) {
            const AnimatorLayer& layer = _layers[i];
            for (const PoolString joint : layer.joints) {
                if (!FindNode(model, joint)) {
                    ReportUnknown(AnimatorNameKind::Node, joint);
                }
            }
            _player->SetLayerMask(i + 1, {layer.joints.data(), layer.joints.size()});
            _player->SetLayerWeight(i + 1, layer.weight);
        }
        ConfigureEvents();
        Optional<uint32_t> root;
        if (_rootMotion) {
            root = _rootNode.Empty() ? FindRootJoint(model) : FindNode(model, _rootNode);
            if (!root && !_rootNode.Empty()) {
                ReportUnknown(AnimatorNameKind::Node, _rootNode);
            }
        }
        _player->SetRootMotion(root);
    }

    void AnimatorComponent::ConfigureEvents() {
        if (_events == _configuredEvents) {
            return;
        }
        _configuredEvents = _events;
        Vector<ModelClipEvent> events;
        for (const AnimatorEvent& authored : _events) {
            if (authored.event.Empty()) {
                continue;  // ReportProblems() says so
            }
            if (const Optional<uint32_t> clip = FindClip(_resource->GetData(), authored.clip)) {
                events.push_back({.clip = *clip, .time = authored.time, .name = authored.event});
            } else {
                ReportUnknown(AnimatorNameKind::Clip, authored.clip);
            }
        }
        _player->SetEvents({events.data(), events.size()});
    }

    void AnimatorComponent::ApplyClip(uint32_t layer, float fade, bool restart) {
        const LayerClip authored = ClipOf(layer);
        if (authored.clip.Empty()) {
            _player->Stop(layer, fade);
            return;
        }
        const Optional<uint32_t> clip = FindClip(_resource->GetData(), authored.clip);
        if (!clip) {
            ReportUnknown(AnimatorNameKind::Clip, authored.clip);
            return;
        }
        _player->Play(layer, {.clip = *clip, .loop = authored.loop, .speed = authored.speed, .fade = fade, .restart = restart});
    }

    LayerClip AnimatorComponent::ClipOf(uint32_t layer) {
        return ClipOfLayer(layer, _clip, _loop, _speed, _layers);
    }

    Optional<uint32_t> AnimatorComponent::FindLayer(PoolString name) const {
        return FindAnimationLayer(_layers, name);
    }

    Optional<uint32_t> AnimatorComponent::RequireLayer(PoolString name) {
        const Optional<uint32_t> layer = FindLayer(name);
        if (!layer) {
            ReportUnknown(AnimatorNameKind::Layer, name);
        }
        return layer;
    }

    void AnimatorComponent::ReportUnknown(AnimatorNameKind kind, PoolString name) {
        if (!_reported.Add(kind, name)) {
            return;
        }
        const SceneNode* const node = TryGetNode();
        LOG_ERROR("[AnimatorComponent] Node '{}': there is no {} named '{}'", node != nullptr ? node->GetName().ToStringView() : StringView{}, EnumUtils<AnimatorNameKind>::ToString(kind),
                  name.ToStringView());
    }

    void AnimatorComponent::MarkChanged() {
        _isPoseStale = true;
        CoreManager::GetFrameDemand().Request();
    }

    void AnimatorComponent::Walk(const Vec3& walked) {
        TransformComponent* const transform = GetNode().FindTransform();
        if (transform == nullptr) {
            return;
        }
        const Vec3 scale = transform->GetScale();
        const Vec3 scaled{walked.x * scale.x, walked.y * scale.y, walked.z * scale.z};
        transform->SetPosition(transform->GetPosition() + transform->GetRotation().Normalized().Rotate(scaled));
    }

    void AnimatorComponent::EmitPassed() {
        const IntrusivePtr<AnimatorComponent> self(this);
        const IntrusivePtr<SceneNode> node(&GetNode());
        // All of them first: a handler may swap the model or edit the layers the names come from
        _emitting.clear();
        for (const ModelPassedEvent& passed : _passed) {
            _emitting.emplace_back(*node, passed.name, _resource->GetData().clips[passed.clip].name, passed.layer > 0 ? _layers[passed.layer - 1].name : PoolString{});
        }
        for (const AnimationEvents::AnimationClipEvent& event : _emitting) {
            // A handler took the component or its node out of the scene: what is left of the step is nobody's
            if (TryGetNode() != node.Get() || node->TryGetScene() == nullptr) {
                break;
            }
            AnimationEvents::AnimationClipEvent::Emit(event);
        }
    }

}  // namespace BECore
