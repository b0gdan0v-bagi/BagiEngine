#include "ParticleEmitter3DComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Origin/OriginShift.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <BECore/Time/FrameDemand.h>
#include <Generated/ParticleEmitter3DComponent.gen.hpp>

namespace BECore {

    namespace {

        // The effect's own speeds and size are in the pixels of a 2D scene, a hundred times too large for the world
        constexpr float kDefaultSpeedMin = 0.4f;
        constexpr float kDefaultSpeedMax = 1.2f;
        constexpr float kDefaultSize = 0.2f;

    }  // namespace

    ParticleEmitter3DComponent::ParticleEmitter3DComponent() {
        // Set here and not in the file's reader, so that a partial `<effect>` keeps them and a save writes what differs from them
        _effect.speedMin = kDefaultSpeedMin;
        _effect.speedMax = kDefaultSpeedMax;
        _effect.size = ParticleCurve(kDefaultSize, 0.0f);
    }

    void ParticleEmitter3DComponent::OnAttached() {
        ParticleEmitterBaseComponent::OnAttached();
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddEmitter(*this, {});
        }
    }

    void ParticleEmitter3DComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveEmitter(*this, {});
            _system = nullptr;
        }
    }

    void ParticleEmitter3DComponent::OnOriginShift(const OriginShift& shift) {
        _simulation.Shift(shift.offset);
    }

    void ParticleEmitter3DComponent::Burst(int32_t count, Color tint) {
        ReservePools();
        _simulation.Burst(_effect, GetSpatialWorld(GetNode()), count < 0 ? _effect.burstCount : count, tint);
        CoreManager::GetFrameDemand().Request();  // the update of this frame may be over
    }

    void ParticleEmitter3DComponent::BurstByAction() {
        Burst();
    }

    void ParticleEmitter3DComponent::StepSimulation(float dt) {
        _simulation.Update(_effect, GetSpatialWorld(GetNode()), dt);
    }

    void ParticleEmitter3DComponent::ReserveGeometry(int32_t maxParticles) {
        _billboards.reserve(static_cast<size_t>(maxParticles));
    }

    BillboardGroup ParticleEmitter3DComponent::BuildGroup(PassKey<SceneSpatialSystem>) {
        const auto frame = _simulation.PrepareBillboards(_effect, GetSourceRect(), GetTextureSize(), _billboards);
        Billboard* const billboards = _billboards.data();
        // The ranges write disjoint billboards and the simulation is not touched until the call returns
        BuildInRanges(_billboards.size(), [&](size_t begin, size_t end) { _simulation.BuildBillboardRange(frame, begin, end, billboards); });
        return {{_billboards.data(), _billboards.size()}, GetTexture(), frame.effect.blend, _lit};
    }

}  // namespace BECore
