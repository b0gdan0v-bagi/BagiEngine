#include "ParticleEmitterBaseComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/ApplicationEvents.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/ParticleEmitterBaseComponent.gen.hpp>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        // From `ParticleParallelBenchTest` (`particles-parallel`): below it a fork-join costs about as much as it saves
        constexpr size_t kDefaultParallelMinParticles = 1024;
        // The smallest range a thread takes: large enough that claiming a range costs little, small enough to balance a draw that has just reached the threshold
        constexpr size_t kMinChunkParticles = 128;

        [[nodiscard]] AnimationFrameClass FrameClassOf(ParticleFrameClass frameClass) {
            switch (frameClass) {
                case ParticleFrameClass::Interactive:
                    return AnimationFrameClass::Interactive;
                case ParticleFrameClass::DecorativeLoop:
                    return AnimationFrameClass::DecorativeLoop;
                default:
                    return AnimationFrameClass::FiniteEffect;
            }
        }

    }  // namespace

    ParticleEmitterBaseComponent::ParticleEmitterBaseComponent() : _parallelMinParticles(kDefaultParallelMinParticles) {}

    void ParticleEmitterBaseComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &ParticleEmitterBaseComponent::OnUpdate>(this);
        SubscribeInScene<InputEvents::ActionEvent, &ParticleEmitterBaseComponent::OnAction>(this);
        // Subscribed after the renderer's own handler, so it runs before the renderer destroys its device
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &ParticleEmitterBaseComponent::OnApplicationCleanUp>(this);

        ResolveSprite();
        ReservePools();
        if (_playOnStart) {
            Play();
        }
    }

    void ParticleEmitterBaseComponent::CollectAssets(Vector<PoolString>& assets) const {
        // As ResolveSprite(): the sprite wins, and an unknown one loads nothing
        assets.push_back(_effect.spriteId.Empty() ? _effect.texturePath : CoreManager::GetTextureLibrary().FindTexturePath(_effect.spriteId, {}));
    }

    void ParticleEmitterBaseComponent::OnApplicationCleanUp() {
        if (const auto& renderer = CoreManager::GetRenderer()) {
            renderer->WaitIdle();
        }
        _texture.Reset();
    }

    void ParticleEmitterBaseComponent::Play() {
        _simulation.Play();
        CoreManager::GetFrameDemand().Request();
    }

    void ParticleEmitterBaseComponent::PlayOneStep() {
        _simulation.PlayOneStep();
        CoreManager::GetFrameDemand().Request();
    }

    void ParticleEmitterBaseComponent::Stop() {
        _simulation.Stop();
    }

    void ParticleEmitterBaseComponent::Clear() {
        _simulation.Clear();
    }

    void ParticleEmitterBaseComponent::AdvancePreview(float dt) {
        if (!IsEnabled()) {
            return;
        }
        PrepareToStep();
        StepSimulation(dt);
    }

    void ParticleEmitterBaseComponent::ResetPreview() {
        Clear();
        if (_playOnStart) {
            Play();
        } else {
            Stop();
        }
    }

    void ParticleEmitterBaseComponent::OnEnabledChanged() {
        if (IsEnabled()) {
            CoreManager::GetFrameDemand().Request();  // no update has run to ask while it slept
        }
    }

    void ParticleEmitterBaseComponent::SetParallelMinParticles(size_t minParticles) {
        _parallelMinParticles = minParticles;
    }

    void ParticleEmitterBaseComponent::SetTexture(IntrusivePtr<ITexture> texture) {
        _texture = ResourceHandle<ITexture>(std::move(texture));
        _loadedPath = PoolString();
    }

    Vec2 ParticleEmitterBaseComponent::GetTextureSize() const {
        return _texture ? Vec2(_texture->GetWidth(), _texture->GetHeight()) : Vec2();
    }

    void ParticleEmitterBaseComponent::BuildInRanges(size_t count, FunctionRef<void(size_t begin, size_t end)> build) const {
        if (_parallelMinParticles != 0 && count >= _parallelMinParticles) {
            CoreManager::GetTaskManager().ParallelFor(count, kMinChunkParticles, build);
        } else {
            build(0, count);
        }
    }

    void ParticleEmitterBaseComponent::ResolveSprite() {
        _resolvedSpriteId = _effect.spriteId;
        _resolvedTexturePath = _effect.texturePath;
        _texture.Reset();
        _loadedPath = PoolString();
        _source = Rect();

        const TextureLibrary& library = CoreManager::GetTextureLibrary();
        _libraryRevision = library.GetRevision();
        PoolString path = _effect.texturePath;
        if (!_effect.spriteId.Empty()) {
            // The sprite wins over the path; an unknown one draws plain squares
            path = PoolString();
            if (const auto* entry = library.GetSprite(_effect.spriteId)) {
                path = entry->texturePath;
                _source = entry->srcRect;
            } else {
                LOG_ERROR("Particle emitter: sprite '{}' not found in TextureLibrary", _effect.spriteId.ToStringView());
            }
        }
        if (path.Empty()) {
            return;
        }
        _texture = CoreManager::GetResourceManager().Load<ITexture>(path.ToStringView());
        if (!_texture) {
            LOG_ERROR("Particle emitter: failed to load texture '{}'", path.ToStringView());
            return;
        }
        _loadedPath = path;
    }

    bool ParticleEmitterBaseComponent::TakeEntryMove() {
        const TextureLibrary& library = CoreManager::GetTextureLibrary();
        if (library.GetRevision() == _libraryRevision) {
            return false;
        }
        _libraryRevision = library.GetRevision();
        // No loaded path: a texture of SetTexture, or nothing was loaded
        if (_loadedPath.Empty() || _resolvedSpriteId.Empty()) {
            return false;
        }
        const SpriteEntry* entry = library.GetSprite(_resolvedSpriteId);
        return entry && (entry->texturePath != _loadedPath || entry->srcRect != _source);
    }

    void ParticleEmitterBaseComponent::ReservePools() {
        const int32_t wanted = std::clamp(_effect.maxParticles, ParticleLimits::kMinParticles, ParticleLimits::kMaxParticles);
        if (wanted <= _reservedParticles) {
            return;
        }
        _reservedParticles = wanted;
        _simulation.Reserve(wanted);
        ReserveGeometry(wanted);
    }

    void ParticleEmitterBaseComponent::PrepareToStep() {
        // The lookup of a loaded texture in the cache is a shared lock per update, no allocation: the price of noticing an evict
        const bool evicted = _texture && !_loadedPath.Empty() && !CoreManager::GetResourceManager().GetCache().Holds(_loadedPath, _texture.Get());
        if (TakeEntryMove() || evicted || _effect.spriteId != _resolvedSpriteId || _effect.texturePath != _resolvedTexturePath) {
            ResolveSprite();
        }
        ReservePools();
    }

    void ParticleEmitterBaseComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& e) {
        PrepareToStep();
        FrameDemand& demand = CoreManager::GetFrameDemand();
        const AnimationFrameClass frameClass = FrameClassOf(_effect.frameClass);
        // A held decorative effect keeps its picture, also in a frame that runs for another reason
        if (frameClass != AnimationFrameClass::DecorativeLoop || !demand.IsDecorativeHeld()) {
            StepSimulation(e.deltaTime);
        }
        // A need of one frame and no token: an emitter of a scene that stops being active is not updated and must not keep the loop awake
        if (NeedsFrames()) {
            demand.Need(frameClass);
        }
    }

    void ParticleEmitterBaseComponent::OnAction(const InputEvents::ActionEvent& e) {
        if (_burstAction.Empty() || e.action != _burstAction) {
            return;
        }
        BurstByAction();
    }

}  // namespace BECore
