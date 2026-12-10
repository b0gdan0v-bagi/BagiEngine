#include "SkeletonComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/SkeletonSpriteSystem.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/SceneEvents.h>
#include <Generated/SkeletonComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr float kHalf = 0.5f;

    }  // namespace

    void SkeletonComponent::OnAttached() {
        // The player is made at the first update: the transform and the rect of the node may be attached after this component
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &SkeletonComponent::OnUpdate>(this);
        CoreManager::GetFrameDemand().Request();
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
        if (field == "skeleton") {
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
        if (field != "skins") {
            ApplyClip(_fade, false);
        }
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
        if (e.deltaTime > 0.0f && !isHeld) {
            // Asked before the step: the one that ends a clip or a fade still moves the pose
            isChanged = isChanged || _player->IsMoving();
            _player->Advance(e.deltaTime);
        }
        if (isChanged) {
            _isPoseStale = false;
            _player->Evaluate();
            WriteState();
        }
        // A need of one frame and no token: a skeleton of a scene that stops being active is not updated and must not keep the loop awake
        if (_player->IsMoving()) {
            demand.Need(_frameClass);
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
        // Build and Draw go together: the textures of the runs are valid until the set is bound again, which only an update does
        _builder->Build(*_pose, box->GetBoxToScene() * Affine2D::Translation({size.x * kHalf, size.y}));
        _builder->Draw(*renderer);
    }

    bool SkeletonComponent::Bind() {
        if (_player) {
            return true;
        }
        if (_hasFailed || _skeleton.Empty()) {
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
        _pose.emplace(data);
        _player.emplace(*_pose);
        _builder.emplace(data, sprites);
        _state.resize(_player->GetTrackCount());
        ApplySkins();
        ApplyClip(0.0f, false);
        MarkChanged();
        return true;
    }

    void SkeletonComponent::Unbind() {
        _builder.reset();
        _player.reset();
        _pose.reset();
        if (_system != nullptr && _resource) {
            _system->Release(*_resource);
        }
        _system = nullptr;
        _resource.Reset();
    }

    void SkeletonComponent::ApplyClip(float fade, bool restart) {
        if (_clip.Empty()) {
            _player->Stop(0, fade);
            return;
        }
        const Optional<uint32_t> clip = _resource->GetData().FindClip(_clip);
        if (!clip) {
            ReportUnknown(SkeletonNameKind::Clip, _clip);
            return;
        }
        _player->Play(0, {.clip = *clip, .loop = _loop, .speed = _speed, .fade = fade, .restart = restart});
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
    }

    void SkeletonComponent::WriteState() {
        for (uint32_t track = 0; track < _state.size(); ++track) {
            SkeletonTrackState& state = _state[track];
            const Optional<uint32_t> clip = _player->GetClip(track);
            state.clip = clip ? _resource->GetData().clips[*clip].name : PoolString{};
            state.time = _player->GetTime(track);
            state.finished = _player->IsFinished(track);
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
