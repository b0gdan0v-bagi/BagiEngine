#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/EnvironmentBinding.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/LitPass.h>
#include <BECore/Renderer/Render3D/MeshMapBinding.h>

namespace BECore {

    namespace {

        constexpr uint32_t kShadowTextureSlot = 1;
        // The slots of a surface shader's maps, in the order of `Lit3D.slang`: the normal map, then the metallic-roughness, occlusion and
        // emissive maps; the shadow map, when there is one, takes the slot before them
        constexpr uint32_t kFirstMapSlot = 1;
        constexpr uint32_t kShadowedFirstMapSlot = 2;
        constexpr uint32_t kSurfaceMapCount = 4;
        // The environment's slot is the last numbered one of every instanced lit shader: the first map slot of the plain one, behind the maps of a
        // surface one. The screen texture, the ambient occlusion, is the slot behind it
        constexpr uint32_t kSurfaceEnvironmentOffset = kSurfaceMapCount;

    }  // namespace

    void LitPass::Begin() {
        _input.device.BeginPass(_input.pass);
        // Before the shadow map is bound: the sky pipeline reads one texture
        if (_input.skyPipeline != nullptr) {
            _input.device.SetPipeline(*_input.skyPipeline);
            SetFrameConstants(_input.device, _input.sky);
            BindEnvironment(_input.device, kLitTextureSlot, *_input.skyTexture);
            DrawFullScreenTriangle(_input.device, _input.width, _input.height);
            if (_input.costs != nullptr) {
                _input.costs->CountOther(FrameCostPass::Main, 1);
            }
        }
        BindShadowMap();
    }

    void LitPass::Continue() {
        PassDesc rest = _input.pass;
        rest.colorLoadOp = PassLoadOp::Load;
        rest.depth->loadOp = PassLoadOp::Load;
        _input.device.BeginPass(rest);
        _pipeline.Restart();
        BindShadowMap();
    }

    void LitPass::Draw(LitPhase phase, FunctionRef<float(uint32_t)> depthOf) {
        // The billboards go among the see-through instances, so with the phase that draws those
        const bool seeThrough = phase == (_input.split.seeThroughLater ? LitPhase::SeeThrough : LitPhase::Main);
        DrawSetGroups(
            _input.device, _input.sets, _input.setDraws.LitDraws(), [this](const InstanceSetDraw& draw) { BindSet(draw); },
            [this, phase](const InstanceSetDraw& draw) { return _input.split.Takes(phase, _input.sets[draw.set]); }, _input.costs, FrameCostPass::Main);
        const auto cut = [this, seeThrough, &depthOf](const InstanceBatch& draw, const auto& drawMeshesUpTo) {
            if (seeThrough) {
                CutByBillboards(draw, drawMeshesUpTo, depthOf);
            }
        };
        DrawBatches(
            _input.device, _input.instances, _input.joints, _input.batches.LitDraws(), [this](const InstanceBatch& draw) { BindLit(draw); }, cut,
            [this, phase](const InstanceBatch& draw) { return _input.split.RangeOf(phase, draw); }, _input.costs, FrameCostPass::Main);
        if (seeThrough) {
            DrawBillboardsUpTo(_input.billboardInstances.count);
        }
    }

    void LitPass::BindShadowMap() {
        if (_input.shadowMap != nullptr) {
            _input.device.SetDepthTexture(kShadowTextureSlot, *_input.shadowMap);
            _shadowSlotTaken = false;
        }
    }

    void LitPass::BindBatch(const InstanceBatch& draw, const LitBinding& binding, bool inDepth) {
        _pipeline.Use(*binding.pipeline);
        if (binding.ownShader) {
            BindMaterial(draw, binding, inDepth);
            _shadowSlotTaken = true;
            return;
        }
        if (_shadowSlotTaken) {
            BindShadowMap();
        }
        BindMeshTexture(kLitTextureSlot, draw.texture, draw.wraps.baseColor);
        const uint32_t firstMapSlot = _input.shadowMap != nullptr ? kShadowedFirstMapSlot : kFirstMapSlot;
        if (draw.surface) {
            const Array<ITexture*, kSurfaceMapCount> maps{draw.normalMap, draw.metallicRoughnessMap, draw.occlusionMap, draw.emissiveMap};
            const Array<TextureWrapping, kSurfaceMapCount> wraps{draw.wraps.normal, draw.wraps.metallicRoughness, draw.wraps.occlusion, draw.wraps.emissive};
            for (uint32_t i = 0; i < kSurfaceMapCount; ++i) {
                BindMeshTexture(firstMapSlot + i, maps[i], wraps[i]);
            }
        }
        const uint32_t environmentSlot = draw.surface ? firstMapSlot + kSurfaceEnvironmentOffset : firstMapSlot;
        BindEnvironment(_input.device, environmentSlot, _input.environment);
        BindOcclusion(environmentSlot + 1, inDepth);
    }

    void LitPass::BindLit(const InstanceBatch& draw) {
        // The depth pass leaves out the see-through instances and those that fade by their own value
        const bool inDepth = !draw.fades && !OpaquePart(draw, _input.split.translucentBegin).Empty();
        BindBatch(draw, _input.batchBindings[static_cast<size_t>(&draw - _input.batches.LitDraws().data())], inDepth);
        // The fade shader of static meshes declares the block of a set's borders, which an instance does not read
        if (draw.fades && !draw.skinned) {
            SetFadeConstants(_input.device, _input.cameraPosition, {});
        }
    }

    void LitPass::BindSet(const InstanceSetDraw& draw) {
        const InstanceBatch& binding = _input.setDraws.Bindings()[draw.set];
        BindBatch(binding, _input.setBindings[draw.set], InstanceBatches::IsOpaque(_input.sets[draw.set].material));
        if (binding.fades) {
            SetFadeConstants(_input.device, _input.cameraPosition, draw.fade);
        }
    }

    void LitPass::BindMaterial(const InstanceBatch& draw, const LitBinding& binding, bool inDepth) {
        const MaterialResource& material = *draw.material;
        if (const Span<const uint8_t> block = material.GetConstants(); !block.empty()) {
            _input.device.SetConstants(ConstantsSlot::Draw, AsByteSpan(block));
        }
        for (uint32_t slot = 0; slot < binding.textureCount; ++slot) {
            const PoolString name = binding.textureNames[slot];
            if (_input.shadowMap != nullptr && name == ShadowTextureNames::shadowMap) {
                _input.device.SetDepthTexture(slot, *_input.shadowMap);
                continue;
            }
            if (name == EnvironmentTextureNames::environmentMap) {
                BindEnvironment(_input.device, slot, _input.environment);
                continue;
            }
            if (name == AmbientOcclusionTextureNames::ambientOcclusionMap) {
                BindOcclusion(slot, inDepth);
                continue;
            }
            // The instance's maps are the material's where it has none of its own (MaterialResource::Apply()), which leaves off a map lying
            // elsewhere than the colour: such a map is never fetched from the material here
            ITexture* texture = nullptr;
            TextureWrapping wrap;
            if (name == SurfaceTextureNames::normalMap) {
                texture = draw.normalMap;
                wrap = draw.wraps.normal;
            } else if (name == SurfaceTextureNames::metallicRoughnessMap) {
                texture = draw.metallicRoughnessMap;
                wrap = draw.wraps.metallicRoughness;
            } else if (name == SurfaceTextureNames::occlusionMap) {
                texture = draw.occlusionMap;
                wrap = draw.wraps.occlusion;
            } else if (name == SurfaceTextureNames::emissiveMap) {
                texture = draw.emissiveMap;
                wrap = draw.wraps.emissive;
            } else if (name == SurfaceTextureNames::baseColor && draw.texture != nullptr) {
                texture = draw.texture;
                wrap = draw.wraps.baseColor;
            } else {
                texture = material.FindTexture(name);
                wrap = material.FindWrapping(name);
            }
            BindMeshTexture(slot, texture, wrap);
        }
    }

    void LitPass::BindMeshTexture(uint32_t slot, ITexture* texture, const TextureWrapping& wrap) {
        BindMeshMap(_input.device, slot, texture, wrap, _input.white, _input.anisotropy);
    }

    void LitPass::BindOcclusion(uint32_t slot, bool inDepth) {
        BindTargetOrWhite(_input.device, slot, inDepth ? _input.occlusion : nullptr, _input.white);
    }

    void LitPass::CutByBillboards(const InstanceBatch& draw, FunctionRef<void(uint32_t)> drawMeshesUpTo, FunctionRef<float(uint32_t)> depthOf) {
        if (_input.billboardInstances.Empty()) {
            return;
        }
        // A translucent mesh writes depth, so what is behind it has to be on the picture before it is: its depth is that of its box's centre
        const uint32_t translucentBegin = _input.split.translucentBegin;
        const InstanceRange seeThrough = SeeThroughPart(draw, translucentBegin);
        for (uint32_t i = seeThrough.first; i < seeThrough.end; ++i) {
            const uint32_t behind = _input.billboards.CountFartherThan(depthOf(_input.batches.TranslucentInstances()[i - translucentBegin]));
            if (behind > _billboardsDrawn) {
                drawMeshesUpTo(i);
                DrawBillboardsUpTo(behind);
            }
        }
    }

    void LitPass::DrawBillboardsUpTo(uint32_t end) {
        while (_billboardsDrawn < end) {
            const BillboardDraw& draw = _input.billboards.Draws()[_billboardDraw];
            const uint32_t drawEnd = draw.firstInstance + draw.instanceCount;
            const uint32_t last = std::min(drawEnd, end);
            _pipeline.Use(*_input.billboardPipelines[static_cast<size_t>(draw.blend)]);
            const BillboardDrawConstants constants{Vec4{_input.cameraRight, 0.0f}, Vec4{_input.cameraUp, 0.0f}, Vec4{draw.lit ? 1.0f : 0.0f, _input.pictureLights, 0.0f, 0.0f},
                                                   BillboardFogShares(draw.blend)};
            _input.device.SetConstants(ConstantsSlot::Draw, ByteSpanOf(constants));
            _input.device.SetTexture(kLitTextureSlot, draw.texture != nullptr ? *draw.texture : _input.white);
            _input.device.SetVertexBuffer(*_input.billboardCorners);
            _input.device.SetIndexBuffer(*_input.billboardIndices, IndexType::Uint16);
            _input.device.SetFrameInstances(_input.billboardInstances, _billboardsDrawn);
            _input.device.DrawIndexedInstanced(static_cast<uint32_t>(kBillboardIndices.size()), 0, 0, last - _billboardsDrawn);
            if (_input.costs != nullptr) {
                _input.costs->CountBillboards(last - _billboardsDrawn);
            }
            _billboardsDrawn = last;
            if (last == drawEnd) {
                ++_billboardDraw;
            }
        }
    }

}  // namespace BECore
