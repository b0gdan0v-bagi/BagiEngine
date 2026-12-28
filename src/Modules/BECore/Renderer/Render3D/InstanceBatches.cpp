#include "InstanceBatches.h"

#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/LodFade.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr uint8_t kOpaqueAlpha = 255;
        constexpr uint8_t kDrawnInBoth = kDrawnInPicture | kDrawnInShadowMap;

        /// An order of addresses, only to bring equal ones together
        uintptr_t AddressOf(const void* pointer) {
            return reinterpret_cast<uintptr_t>(pointer);
        }

        /// The maps of a surface, in the order of their slots; one place to name them for the comparisons and the order
        template <class T>
        Array<ITexture*, 4> MapsOf(const T& bound) {
            return {bound.normalMap, bound.metallicRoughnessMap, bound.occlusionMap, bound.emissiveMap};
        }

        /// Negative, zero or positive as the maps of @p a come before, equal or after those of @p b by address
        int CompareMaps(const Array<ITexture*, 4>& a, const Array<ITexture*, 4>& b) {
            for (size_t i = 0; i < a.size(); ++i) {
                if (a[i] != b[i]) {
                    return AddressOf(a[i]) < AddressOf(b[i]) ? -1 : 1;
                }
            }
            return 0;
        }

        /// The modes as one number, only to bring equal ones together
        uint32_t PackedWraps(const SurfaceWraps& wraps) {
            uint32_t packed = 0;
            for (const TextureWrapping& wrapping : {wraps.baseColor, wraps.normal, wraps.metallicRoughness, wraps.occlusion, wraps.emissive}) {
                packed = static_cast<uint32_t>((packed * kTextureWrapCount + static_cast<size_t>(wrapping.u)) * kTextureWrapCount + static_cast<size_t>(wrapping.v));
            }
            return packed;
        }

        bool BindSame(const InstanceBatch& a, const InstanceBatch& b) {
            return a.mesh == b.mesh && a.texture == b.texture && MapsOf(a) == MapsOf(b) && a.surface == b.surface && a.cull == b.cull && a.material == b.material && a.cutout == b.cutout &&
                   a.fades == b.fades && a.wraps == b.wraps && a.refusesDecals == b.refusesDecals;
        }

        /// MeshInstance::fade in [-1, 1], 0 for what is no number
        float FadeOf(const MeshInstance& instance) {
            return std::isfinite(instance.fade) ? std::clamp(instance.fade, -1.0f, 1.0f) : 0.0f;
        }

        /// The renderer's shaders drop the pixels; a material's own shader does not
        bool CanFade(const Material& material) {
            return material.asset == nullptr || material.asset->GetShader().Empty();
        }

        bool Fades(const MeshInstance& instance) {
            return FadeOf(instance) != 0.0f && CanFade(instance.material);
        }

        InstanceBatch ShadowDrawOf(const InstanceBatch& lit) {
            return InstanceBatch{.mesh = lit.mesh,
                                 .texture = lit.cutout ? lit.texture : nullptr,
                                 .cull = lit.cull,
                                 .skinned = lit.skinned,
                                 .cutout = lit.cutout,
                                 .wraps = {.baseColor = lit.cutout ? lit.wraps.baseColor : TextureWrapping{}}};
        }

        /// Adds @p count instances from @p first to the last draw of @p draws when that binds what @p draw does, or starts one with them. Runs of
        /// one binding meet where the instances between them are not drawn
        void Append(Vector<InstanceBatch>& draws, InstanceBatch draw, uint32_t first, uint32_t count) {
            if (!draws.empty() && BindSame(draws.back(), draw)) {
                draws.back().instanceCount += count;
                return;
            }
            draw.firstInstance = first;
            draw.instanceCount = count;
            draws.push_back(draw);
        }

    }  // namespace

    uint8_t InstanceBatches::PassesOf(const MeshInstance& instance, bool shadowed) {
        const float fade = FadeOf(instance);
        if (fade == 0.0f) {
            return kDrawnInBoth;
        }
        const bool hasLargerShare = fade > 0.0f ? fade >= 0.5f : -fade < 0.5f;
        if (hasLargerShare) {
            return kDrawnInBoth;
        }
        if (!CanFade(instance.material)) {
            return 0;
        }
        // Without a shadow map its bit is unread, and keeping it lets both passes share one run of the data
        return shadowed ? kDrawnInPicture : kDrawnInBoth;
    }

    CullMode InstanceBatches::CullOf(const Material& material) {
        if (material.doubleSided) {
            return CullMode::None;
        }
        return material.asset != nullptr ? material.asset->GetAsset().cull : CullMode::Back;
    }

    bool InstanceBatches::IsOpaque(const Material& material) {
        const bool keepsListOrder = material.asset != nullptr && material.asset->KeepsListOrder();
        return !keepsListOrder && (material.alphaCutoff > 0.0f || material.tint.a == kOpaqueAlpha);
    }

    InstanceBatches::Key InstanceBatches::KeyOf(Mesh* mesh, const Material& material, bool fades, bool refusesDecals) {
        const bool alphaTested = material.alphaCutoff > 0.0f;
        const bool skinned = mesh != nullptr && mesh->JointCount() != 0;
        const MaterialResource* const own = material.asset != nullptr && material.asset->HasOwnPipeline() ? material.asset : nullptr;
        const bool ownShader = !CanFade(material);
        const bool opaque = IsOpaque(material);
        return Key{.mesh = mesh,
                   .texture = material.texture.Get(),
                   .normalMap = material.normalMap.Get(),
                   .metallicRoughnessMap = material.metallicRoughnessMap.Get(),
                   .occlusionMap = material.occlusionMap.Get(),
                   .emissiveMap = material.emissiveMap.Get(),
                   .surface = fades || skinned || alphaTested || material.translucency > 0.0f || material.normalMap || material.metallicRoughnessMap || material.occlusionMap || material.emissiveMap ||
                              material.doubleSided,
                   .cull = CullOf(material),
                   .opaque = opaque,
                   .skinned = skinned,
                   .material = own,
                   .cutout = alphaTested && !skinned && !ownShader,
                   .fades = fades,
                   .wraps = material.wraps,
                   .refusesDecals = refusesDecals && opaque};
    }

    InstanceBatch InstanceBatches::DrawOf(const Key& key) {
        return InstanceBatch{.mesh = key.mesh,
                             .texture = key.texture,
                             .normalMap = key.normalMap,
                             .surface = key.surface,
                             .cull = key.cull,
                             .skinned = key.skinned,
                             .material = key.material,
                             .metallicRoughnessMap = key.metallicRoughnessMap,
                             .occlusionMap = key.occlusionMap,
                             .emissiveMap = key.emissiveMap,
                             .cutout = key.cutout,
                             .fades = key.fades,
                             .wraps = key.wraps,
                             .refusesDecals = key.refusesDecals};
    }

    InstanceBatch InstanceBatches::BindingOf(Mesh& mesh, const Material& material) {
        return DrawOf(KeyOf(&mesh, material, false, false));
    }

    InstanceData InstanceBatches::MakeData(const MeshInstance& instance) {
        return DataOf(instance, ColorToLinear(instance.material.tint), 0, {});
    }

    void InstanceBatches::Bend(InstanceData& data, float bend, const Vec3& root, float phase) {
        if (!(bend > 0.0f) || !std::isfinite(bend)) {
            return;
        }
        data.pbr.w = bend;
        data.lights = Vec4(root, phase);
        data.params.w = 0.0f;
    }

    void InstanceBatches::Fade(InstanceData& data, const Vec3& root, float size) {
        // `lights.w` stays: Bend() has the turn of the sway there
        data.lights = Vec4(root, data.lights.w);
        data.params.x = size > 0.0f && std::isfinite(size) ? size : 1.0f;
        data.params.w = 0.0f;
    }

    bool InstanceBatches::HasSameKeys(Span<const MeshInstance> instances, bool tellsDecalReceivers) const {
        if (_keys.size() != instances.size()) {
            return false;
        }
        for (size_t i = 0; i < instances.size(); ++i) {
            if (_keys[i] != KeyOf(instances[i].mesh, instances[i].material, Fades(instances[i]), tellsDecalReceivers && !instances[i].receiveDecals)) {
                return false;
            }
        }
        return true;
    }

    void InstanceBatches::MakeOrder(Span<const MeshInstance> instances, bool tellsDecalReceivers) {
        _keys.clear();
        _gathered.clear();
        _skinnedCount = 0;
        for (uint32_t i = 0; i < instances.size(); ++i) {
            const Key key = KeyOf(instances[i].mesh, instances[i].material, Fades(instances[i]), tellsDecalReceivers && !instances[i].receiveDecals);
            _keys.push_back(key);
            _skinnedCount += key.skinned ? 1 : 0;
            if (key.mesh != nullptr && key.opaque) {
                _gathered.push_back(Gathered{key, i});
            }
        }

        // Equal groups are brought together to learn where each appears first, then put in that order
        eastl::sort(_gathered.begin(), _gathered.end(), [](const Gathered& a, const Gathered& b) {
            if (a.key.mesh != b.key.mesh) {
                return AddressOf(a.key.mesh) < AddressOf(b.key.mesh);
            }
            if (a.key.cull != b.key.cull) {
                return a.key.cull < b.key.cull;
            }
            if (a.key.cutout != b.key.cutout) {
                return b.key.cutout;
            }
            if (a.key.texture != b.key.texture) {
                return AddressOf(a.key.texture) < AddressOf(b.key.texture);
            }
            if (const int byMaps = CompareMaps(MapsOf(a.key), MapsOf(b.key)); byMaps != 0) {
                return byMaps < 0;
            }
            if (a.key.wraps != b.key.wraps) {
                return PackedWraps(a.key.wraps) < PackedWraps(b.key.wraps);
            }
            if (a.key.surface != b.key.surface) {
                return b.key.surface;
            }
            if (a.key.fades != b.key.fades) {
                return b.key.fades;
            }
            if (a.key.material != b.key.material) {
                return AddressOf(a.key.material) < AddressOf(b.key.material);
            }
            if (a.key.refusesDecals != b.key.refusesDecals) {
                return b.key.refusesDecals;
            }
            return a.index < b.index;
        });
        FindFirsts();
        eastl::sort(_gathered.begin(), _gathered.end(), [](const Gathered& a, const Gathered& b) {
            if (a.meshFirst != b.meshFirst) {
                return a.meshFirst < b.meshFirst;
            }
            if (a.cullFirst != b.cullFirst) {
                return a.cullFirst < b.cullFirst;
            }
            if (a.key.cutout != b.key.cutout) {
                return b.key.cutout;
            }
            if (a.groupFirst != b.groupFirst) {
                return a.groupFirst < b.groupFirst;
            }
            return a.index < b.index;
        });

        _order.clear();
        for (const Gathered& entry : _gathered) {
            _order.push_back(entry.index);
        }
        _opaqueCount = static_cast<uint32_t>(_order.size());
        for (uint32_t i = 0; i < _keys.size(); ++i) {
            if (_keys[i].mesh != nullptr && !_keys[i].opaque) {
                _order.push_back(i);
            }
        }
        MakeRuns();
    }

    void InstanceBatches::MakeRuns() {
        _runs.clear();
        for (uint32_t position = 0; position < _order.size(); ++position) {
            const InstanceBatch draw = DrawOf(_keys[_order[position]]);
            if (!_runs.empty() && BindSame(_runs.back().draw, draw)) {
                _runs.back().end = position + 1;
                continue;
            }
            _runs.push_back(Run{draw, position, position + 1});
        }
    }

    void InstanceBatches::FindFirsts() {
        // Sorted so that each group is a run, with the groups of a cull mode and the cull modes of a mesh next to each other
        const size_t count = _gathered.size();
        for (size_t mesh = 0; mesh < count;) {
            size_t mode = mesh;
            uint32_t meshFirst = _gathered[mesh].index;
            while (mode < count && _gathered[mode].key.mesh == _gathered[mesh].key.mesh) {
                size_t end = mode;
                uint32_t cullFirst = _gathered[mode].index;
                uint32_t groupFirst = _gathered[mode].index;
                for (; end < count && _gathered[end].key.mesh == _gathered[mode].key.mesh && _gathered[end].key.cull == _gathered[mode].key.cull; ++end) {
                    Gathered& entry = _gathered[end];
                    // Every gathered element is opaque, so equal keys are one group; in list order, so its first element has its first index
                    if (end != mode && entry.key != _gathered[end - 1].key) {
                        groupFirst = entry.index;
                    }
                    entry.groupFirst = groupFirst;
                    cullFirst = eastl::min(cullFirst, entry.index);
                }
                meshFirst = eastl::min(meshFirst, cullFirst);
                for (; mode < end; ++mode) {
                    _gathered[mode].cullFirst = cullFirst;
                }
            }
            for (; mesh < mode; ++mesh) {
                _gathered[mesh].meshFirst = meshFirst;
            }
        }
    }

    template <bool kFiltered>
    void InstanceBatches::GatherJoints(Span<const MeshInstance> instances, Span<const uint8_t> visibility) {
        _joints.clear();
        _firstJoints.assign(instances.size(), 0);
        Span<const Mat4> copied;
        uint32_t copiedAt = 0;
        for (size_t i = 0; i < instances.size(); ++i) {
            const MeshInstance& instance = instances[i];
            if (instance.mesh == nullptr || instance.mesh->JointCount() == 0) {
                continue;
            }
            if constexpr (kFiltered) {
                if (visibility[i] == 0) {
                    continue;
                }
            }
            if (instance.joints.data() != copied.data() || instance.joints.size() != copied.size()) {
                copied = instance.joints;
                copiedAt = static_cast<uint32_t>(_joints.size());
                _joints.insert(_joints.end(), copied.begin(), copied.end());
            }
            _firstJoints[i] = copiedAt;
        }
    }

    template <bool kFiltered>
    void InstanceBatches::GatherTranslucent(Span<const uint8_t> visibility) {
        _translucent.clear();
        for (size_t position = _opaqueCount; position < _order.size(); ++position) {
            const uint32_t index = _order[position];
            if constexpr (kFiltered) {
                if ((visibility[index] & kDrawnInPicture) == 0) {
                    continue;
                }
            }
            _translucent.push_back(index);
        }
    }

    InstanceData InstanceBatches::DataOf(const MeshInstance& instance, const Vec4& linearTint, uint32_t firstJoint, const ObjectLights& lights) {
        const Material& material = instance.material;
        const Rect& uv = material.uvRect;
        // A scale of 0 over the white texture, which stands in for a missing normal map, leaves the surface as it is
        const Vec4 params{static_cast<float>(firstJoint), material.normalMap ? material.normalScale : 0.0f, eastl::max(material.alphaCutoff, 0.0f), static_cast<float>(lights.count)};
        const Vec4 pbr{material.metallic, material.roughness, material.occlusionStrength, Fades(instance) ? EncodeInstanceFade(FadeOf(instance)) : 0.0f};
        // A NaN fails the comparison and lets nothing through
        const float translucency = material.translucency > 0.0f ? eastl::min(material.translucency, 1.0f) : 0.0f;
        return InstanceData{instance.model, linearTint, Vec4{uv.x, uv.y, uv.w, uv.h}, params, lights.indices, pbr, Vec4{material.emissive, translucency}};
    }

    void InstanceBatches::AddData(const MeshInstance& instance, uint32_t firstJoint, const ObjectLights& lights) {
        const Color& tint = instance.material.tint;
        const Vec4 linearTint{_srgbToLinear[tint.r], _srgbToLinear[tint.g], _srgbToLinear[tint.b], static_cast<float>(tint.a) / Details::kByteMax};
        _data.push_back(DataOf(instance, linearTint, firstJoint, lights));
    }

    template <bool kFiltered>
    void InstanceBatches::WriteDraws(Span<const MeshInstance> instances, Span<const uint8_t> visibility, Span<const ObjectLights> lights) {
        const ObjectLights none;
        // Adds the instances of @p run that @p pass draws and returns how many
        const auto addRun = [&](const Run& run, uint8_t pass) {
            const size_t first = _data.size();
            for (uint32_t position = run.begin; position < run.end; ++position) {
                const uint32_t index = _order[position];
                if constexpr (kFiltered) {
                    if ((visibility[index] & pass) == 0) {
                        continue;
                    }
                }
                AddData(instances[index], _firstJoints[index], lights.empty() ? none : lights[index]);
            }
            return static_cast<uint32_t>(_data.size() - first);
        };
        // Both passes draw the same instances when nothing is filtered, or when each is drawn in both or in none
        bool sameSet = true;
        if constexpr (kFiltered) {
            sameSet = eastl::all_of(_order.begin(), _order.end(), [visibility](uint32_t index) { return visibility[index] == 0 || visibility[index] == kDrawnInBoth; });
        }
        for (const Run& run : _runs) {
            const auto first = static_cast<uint32_t>(_data.size());
            const uint32_t count = addRun(run, kDrawnInPicture);
            if (count == 0) {
                continue;
            }
            Append(_litDraws, run.draw, first, count);
            if (sameSet) {
                Append(_shadowDraws, ShadowDrawOf(run.draw), first, count);
            }
        }
        // `_data` holds the lit pass alone so far, and its last instances are those that keep the list order
        GatherTranslucent<kFiltered>(visibility);
        _translucentBegin = static_cast<uint32_t>(_data.size() - _translucent.size());
        if (!sameSet) {
            for (const Run& run : _runs) {
                const auto first = static_cast<uint32_t>(_data.size());
                const uint32_t count = addRun(run, kDrawnInShadowMap);
                if (count != 0) {
                    Append(_shadowDraws, ShadowDrawOf(run.draw), first, count);
                }
            }
        }
    }

    void InstanceBatches::ListIndices(Span<const uint8_t> visibility, Vector<uint32_t>& indices) const {
        indices.clear();
        // The order WriteDraws() adds the data in
        const auto addPass = [&](uint8_t pass) {
            for (const Run& run : _runs) {
                for (uint32_t position = run.begin; position < run.end; ++position) {
                    const uint32_t index = _order[position];
                    if (visibility.empty() || (visibility[index] & pass) != 0) {
                        indices.push_back(index);
                    }
                }
            }
        };
        addPass(kDrawnInPicture);
        // The shadow pass has data of its own only where it draws other instances than the lit one
        if (indices.size() < _data.size()) {
            addPass(kDrawnInShadowMap);
        }
        ASSERT(indices.size() == _data.size(), "InstanceBatches: the list indices are those of the data");
    }

    bool InstanceBatches::Build(Span<const MeshInstance> instances, Span<const uint8_t> visibility, Span<const ObjectLights> lights, bool tellsDecalReceivers) {
        BE_PROFILE_SCOPE("InstanceBatches::Build");
        ASSERT(visibility.empty() || visibility.size() == instances.size(), "InstanceBatches: the visibility is per instance");
        ASSERT(lights.empty() || lights.size() == instances.size(), "InstanceBatches: the lights are per instance");
        const bool reorder = !HasSameKeys(instances, tellsDecalReceivers);
        if (reorder) {
            MakeOrder(instances, tellsDecalReceivers);
            // Room for every instance apart in both passes and for every pose, so that no later view of the same list asks for more
            _data.reserve(2 * _order.size());
            _translucent.reserve(_order.size() - _opaqueCount);
            _litDraws.reserve(_order.size());
            _shadowDraws.reserve(_order.size());
            GatherJoints<false>(instances, {});
        }
        // Without a skinned instance the order's pass left `_joints` empty and `_firstJoints` zero for the list's length
        if (_skinnedCount != 0) {
            if (visibility.empty()) {
                GatherJoints<false>(instances, {});
            } else {
                GatherJoints<true>(instances, visibility);
            }
        }
        _data.clear();
        _litDraws.clear();
        _shadowDraws.clear();
        if (visibility.empty()) {
            WriteDraws<false>(instances, {}, lights);
        } else {
            WriteDraws<true>(instances, visibility, lights);
        }
        return reorder;
    }

}  // namespace BECore
