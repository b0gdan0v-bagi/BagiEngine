#include "SkeletonPreview.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Skeleton2D/SkeletonAnimator.h>
#include <BECore/Skeleton2D/SkeletonBatch.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Skeleton2D/SkeletonResource.h>
#include <BECore/Skeleton2D/SkeletonSprites.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr Color kBackground{48, 48, 56, 255};

        /// Of the target's side that the larger side of the setup pose's bounds takes; the rest is the margin
        constexpr float kFitShare = 0.9f;
        constexpr float kHalf = 0.5f;

    }  // namespace

    struct SkeletonPreview::Skeleton {
        explicit Skeleton(IntrusivePtr<SkeletonResource> loaded)
            : resource(std::move(loaded)), pose(resource->GetData()), setup(resource->GetData()), animator(pose), sprites(resource->GetData()), builder(resource->GetData(), sprites) {
            setup.ResetToSetup();
            setup.ComputeWorld();
            animator.Evaluate();
        }

        [[nodiscard]] const SkeletonData& Data() const {
            return resource->GetData();
        }

        IntrusivePtr<SkeletonResource> resource;
        SkeletonPose pose;
        SkeletonPose setup;  // never animated: what the fit is taken from
        SkeletonAnimator animator;
        SkeletonSpriteSet sprites;
        SkeletonBatchBuilder builder;
    };

    SkeletonPreview::SkeletonPreview(PoolString path) : _path(path) {}

    SkeletonPreview::~SkeletonPreview() {
        ReleaseGpu();
    }

    void SkeletonPreview::Reload() {
        ReleaseGpu();
        _skeleton.reset();
        _isRead = false;
        _problem = {};
        _passedCount = 0;
        _passedNext = 0;
    }

    SkeletonPreview::Skeleton* SkeletonPreview::Read() {
        if (_isRead) {
            return _skeleton.get();
        }
        _isRead = true;
        const auto handle = CoreManager::GetResourceManager().Load<SkeletonResource>(_path.ToStringView());
        if (!handle || handle->GetState() != ResourceState::Loaded) {
            return nullptr;
        }
        _skeleton = MakeUnique<Skeleton>(handle.GetPtr());
        ApplySkins();
        if (!_isRestChosen && !_skeleton->Data().clips.empty()) {
            SelectClip(_skeleton->Data().FindClip(_clipName).value_or(0));
        }
        return _skeleton.get();
    }

    const SkeletonData* SkeletonPreview::GetData() {
        const Skeleton* const skeleton = Read();
        return skeleton != nullptr ? &skeleton->Data() : nullptr;
    }

    void SkeletonPreview::SelectClip(Optional<uint32_t> clip) {
        Skeleton* const skeleton = Read();
        if (skeleton == nullptr || (clip && *clip >= skeleton->Data().clips.size())) {
            return;
        }
        _isRestChosen = !clip;
        _passedCount = 0;
        _passedNext = 0;
        if (clip) {
            _clipName = skeleton->Data().clips[*clip].name;
            skeleton->animator.Play(0, {.clip = *clip, .restart = true});
        } else {
            skeleton->animator.Stop(0);
        }
        skeleton->animator.Evaluate();
    }

    Optional<uint32_t> SkeletonPreview::GetClip() const {
        return _skeleton ? _skeleton->animator.GetClip(0) : Optional<uint32_t>();
    }

    void SkeletonPreview::SetPlaying(bool playing) {
        _isPlaying = playing;
        if (const Optional<uint32_t> clip = GetClip(); playing && clip) {
            // Back to a loop after a seek: of the clip that plays already only the loop and the speed are taken
            _skeleton->animator.Play(0, {.clip = *clip});
        }
    }

    void SkeletonPreview::Seek(float seconds) {
        const Optional<uint32_t> clip = GetClip();
        if (!clip) {
            return;
        }
        _isPlaying = false;
        // A looping time wraps its end to its start, so a seek is made on a one-shot
        _skeleton->animator.Play(0, {.clip = *clip, .loop = false});
        _skeleton->animator.SetTime(0, seconds);
        _skeleton->animator.Evaluate();
    }

    float SkeletonPreview::GetTime() const {
        return _skeleton ? _skeleton->animator.GetTime(0) : 0.0f;
    }

    void SkeletonPreview::Advance(float seconds) {
        if (!_isPlaying || !GetClip()) {
            return;
        }
        for (const SkeletonPassedEvent& event : _skeleton->animator.Advance(seconds)) {
            Remember(event.name, _skeleton->Data().clips[event.clip].name);
        }
        _skeleton->animator.Evaluate();
    }

    void SkeletonPreview::Remember(PoolString name, PoolString clip) {
        _passed[_passedNext] = {name, clip};
        _passedNext = (_passedNext + 1) % kEventRing;
        _passedCount = _passedCount < kEventRing ? _passedCount + 1 : kEventRing;
    }

    const SkeletonPreview::PassedEvent& SkeletonPreview::GetPassed(size_t newestFirst) const {
        ASSERT(newestFirst < _passedCount, "no such remembered event");
        return _passed[(_passedNext + kEventRing - 1 - newestFirst) % kEventRing];
    }

    void SkeletonPreview::SetSkinOn(uint32_t skin, bool on) {
        Skeleton* const skeleton = Read();
        if (skeleton == nullptr || skin == 0 || skin >= skeleton->Data().skins.size()) {
            return;
        }
        const PoolString name = skeleton->Data().skins[skin].name;
        const auto found = eastl::find(_skinsOn.begin(), _skinsOn.end(), name);
        if (on == (found != _skinsOn.end())) {
            return;
        }
        if (on) {
            _skinsOn.push_back(name);
        } else {
            _skinsOn.erase(found);
        }
        ApplySkins();
    }

    bool SkeletonPreview::IsSkinOn(uint32_t skin) const {
        if (!_skeleton || skin >= _skeleton->Data().skins.size()) {
            return false;
        }
        return skin == 0 || eastl::find(_skinsOn.begin(), _skinsOn.end(), _skeleton->Data().skins[skin].name) != _skinsOn.end();
    }

    void SkeletonPreview::ApplySkins() {
        Vector<uint32_t> indices;
        // In the order of the file, so the order the person ticked them in does not matter to which one wins
        for (uint32_t skin = 1; skin < _skeleton->Data().skins.size(); ++skin) {
            if (IsSkinOn(skin)) {
                indices.push_back(skin);
            }
        }
        _skeleton->builder.SetSkins({indices.data(), indices.size()});
        _isFitStale = true;
    }

    Span<const Affine2D> SkeletonPreview::GetBoneMaps() const {
        return _skeleton ? _skeleton->pose.World() : Span<const Affine2D>();
    }

    uint32_t SkeletonPreview::GetSpriteCount() const {
        return _skeleton ? _skeleton->sprites.GetSpriteCount() : 0;
    }

    uint32_t SkeletonPreview::GetResolvedCount() const {
        return _skeleton ? _skeleton->sprites.GetResolved() : 0;
    }

    PoolString SkeletonPreview::GetSpriteName(uint32_t index) const {
        return _skeleton && index < _skeleton->sprites.GetSpriteCount() ? _skeleton->sprites.GetName(index) : PoolString{};
    }

    bool SkeletonPreview::IsSpriteResolved(uint32_t index) const {
        return _skeleton && index < _skeleton->sprites.GetSpriteCount() && static_cast<bool>(_skeleton->sprites.GetSprite(index).texture);
    }

    void SkeletonPreview::BindSprites(IRenderer& renderer) {
        const uint32_t revision = CoreManager::GetTextureLibrary().GetRevision();
        if (_isBound && revision == _boundRevision) {
            return;
        }
        if (_isBound) {
            // A frame in flight may still draw a picture that the new bind lets go of
            renderer.WaitIdle();
        }
        _skeleton->sprites.Bind(ResolveLibrarySprite);
        _isBound = true;
        _boundRevision = revision;
        _isFitStale = true;
    }

    Optional<Affine2D> SkeletonPreview::MakeFit() {
        SkeletonBatchBuilder& builder = _skeleton->builder;
        builder.Build(_skeleton->setup, Affine2D::Identity());
        const Span<const GeometryVertex> vertices = builder.Vertices();
        if (vertices.empty()) {
            return std::nullopt;
        }
        Vec2 low{vertices[0].x, vertices[0].y};
        Vec2 high = low;
        for (const GeometryVertex& vertex : vertices) {
            low = {std::fmin(low.x, vertex.x), std::fmin(low.y, vertex.y)};
            high = {std::fmax(high.x, vertex.x), std::fmax(high.y, vertex.y)};
        }
        const float extent = std::fmax(high.x - low.x, high.y - low.y);
        const float scale = static_cast<float>(kSide) * kFitShare / extent;
        if (!(extent > 0.0f) || !std::isfinite(scale)) {
            return std::nullopt;
        }
        const Vec2 middle = (low + high) * kHalf;
        const float centre = static_cast<float>(kSide) * kHalf;
        return Affine2D::Translation({centre - middle.x * scale, centre - middle.y * scale}) * Affine2D::Scale({scale, scale});
    }

    const IRenderTarget* SkeletonPreview::Render(IRenderer& renderer) {
        if (renderer.GetId() != _rendererId) {
            ReleaseGpu();
            ReleaseTarget();
            _rendererId = renderer.GetId();
        }
        _problem = {};
        Skeleton* const skeleton = Read();
        if (skeleton == nullptr) {
            _problem = kNotLoaded;
            return nullptr;
        }
        BindSprites(renderer);
        if (_isFitStale) {
            _isFitStale = false;
            _fit = MakeFit();
        }
        if (!_fit) {
            _problem = kNothingToFit;
            return nullptr;
        }
        if (!_isTargetAsked) {
            _isTargetAsked = true;
            _target = renderer.CreateRenderTarget(kSide, kSide);
        }
        if (!_target) {
            _problem = kNoTarget;
            return nullptr;
        }

        // Built and drawn together: the textures of the runs are valid until the set is bound again
        skeleton->builder.Build(skeleton->pose, *_fit);
        renderer.Clear(kBackground);  // names the colour of the pass, so before the target is set
        renderer.SetRenderTarget(_target.Get());
        const ViewTransform view = renderer.GetViewTransform();
        const float opacity = renderer.GetOpacity();
        renderer.SetViewTransform({});  // the positions are pixels of the target
        renderer.SetOpacity(1.0f);
        skeleton->builder.Draw(renderer);
        renderer.SetViewTransform(view);
        renderer.SetOpacity(opacity);
        renderer.UnsetRenderTarget();
        return _target.Get();
    }

    void SkeletonPreview::ReleaseTarget() {
        _target.Reset();
        _isTargetAsked = false;
    }

    void SkeletonPreview::ReleaseGpu() {
        if (_skeleton && _isBound) {
            // A frame in flight may still draw from the textures
            const IntrusivePtr<IRenderer>& current = CoreManager::GetRenderer();
            if (current && current->GetId() == _rendererId) {
                current->WaitIdle();
            }
            _skeleton->sprites.Release();
        }
        _isBound = false;
        _isFitStale = true;
        _fit.reset();
    }

}  // namespace BECore
