#include "ParticleEmitterComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <Generated/ParticleEmitterComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr size_t kVerticesPerQuad = 4;
        constexpr size_t kIndicesPerQuad = 6;
        constexpr float kHalf = 0.5f;

    }  // namespace

    void ParticleEmitterComponent::Burst(float x, float y, int32_t count, Color tint) {
        ReservePools();
        _simulation.Burst(_effect, Vec2(x, y), count < 0 ? _effect.burstCount : count, tint);
        CoreManager::GetFrameDemand().Request();  // the update of this frame may be over
    }

    void ParticleEmitterComponent::BurstAtCenter(int32_t count, Color tint) {
        const Rect rect = NodeRect();
        Burst(rect.x + rect.w * kHalf, rect.y + rect.h * kHalf, count, tint);
    }

    void ParticleEmitterComponent::BurstByAction() {
        BurstAtCenter();
    }

    void ParticleEmitterComponent::StepSimulation(float dt) {
        _simulation.Update(_effect, NodeRect(), dt);
    }

    void ParticleEmitterComponent::ReserveGeometry(int32_t maxParticles) {
        ParticleSimulation::ReserveGeometry(maxParticles, _vertices, _indices);
    }

    void ParticleEmitterComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        // A warning: `Burst` with a point of its own needs no box
        if (node.FindTransform() == nullptr) {
            problems.Add(ContentSeverity::Warning, {}, "the node has no TransformComponent, so the emitter is at (0, 0) of the scene");
        }
    }

    Rect ParticleEmitterComponent::NodeRect() const {
        // The emission area is scaled with its node and does not turn with it
        const Optional<NodeBox> box = FindNodeBox(GetNode());
        return box ? box->GetUprightRect() : Rect();
    }

    void ParticleEmitterComponent::OnDraw() {
        if (_simulation.GetLiveCount() == 0) {
            return;
        }
        const auto& renderer = CoreManager::GetRenderer();
        if (!renderer) {
            return;
        }
        ITexture* texture = GetTexture();
        const Vec2 textureSize = texture ? Vec2(texture->GetWidth(), texture->GetHeight()) : Vec2();
        const auto frame = _simulation.PrepareGeometry(_effect, GetSourceRect(), textureSize, _vertices, _indices);
        const size_t quads = _simulation.GetLiveCount();
        GeometryVertex* vertices = _vertices.data();
        // The ranges write disjoint vertices and the simulation is not touched until the call returns
        BuildInRanges(quads, [&](size_t begin, size_t end) { _simulation.BuildQuads(frame, begin, end, vertices); });
        const ScopedBlendMode blend(*renderer, _effect.blend);
        renderer->DrawGeometry(texture, {_vertices.data(), quads * kVerticesPerQuad}, {_indices.data(), quads * kIndicesPerQuad}, 0.0f, 0.0f);
    }

}  // namespace BECore
