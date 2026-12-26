#include "DecalBatches.h"

#include <EASTL/sort.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kHalfSide = 0.5f;
        /// A box whose volume is a smaller share than this of the product of its sides is flat: nothing lies inside it
        constexpr float kMinVolumeShare = 1.0e-6f;
        /// The slope of a fade over no way at all: a cut
        constexpr float kHardCut = 1.0e4f;
        /// A distance no surface is at, for a decal without a draw distance
        constexpr float kNoDistanceLimit = 1.0e20f;

        /// What a decal binds, and so which decals are one draw
        struct Binding {
            ITexture* texture = nullptr;
            ITexture* normalMap = nullptr;
            ITexture* metallicRoughnessMap = nullptr;
            SurfaceWraps wraps;
            BlendMode blend = BlendMode::Alpha;

            [[nodiscard]] bool operator==(const Binding&) const = default;
        };

        Binding BindingOf(const Decal& decal) {
            const Material& material = decal.material;
            Binding binding{material.texture.Get(), material.normalMap.Get(), material.metallicRoughnessMap.Get(), {}, decal.blend};
            // The wrap of a map that is not there says nothing: it must not split a draw
            if (binding.texture != nullptr) {
                binding.wraps.baseColor = material.wraps.baseColor;
            }
            if (binding.normalMap != nullptr) {
                binding.wraps.normal = material.wraps.normal;
            }
            if (binding.metallicRoughnessMap != nullptr) {
                binding.wraps.metallicRoughness = material.wraps.metallicRoughness;
            }
            return binding;
        }

        /// The modes as one number, only to bring equal ones together
        uint32_t PackedWraps(const SurfaceWraps& wraps) {
            uint32_t packed = 0;
            for (const TextureWrapping& wrapping : {wraps.baseColor, wraps.normal, wraps.metallicRoughness}) {
                packed = static_cast<uint32_t>((packed * kTextureWrapCount + static_cast<size_t>(wrapping.u)) * kTextureWrapCount + static_cast<size_t>(wrapping.v));
            }
            return packed;
        }

        /// An order of bindings, only to bring equal ones together
        bool IsBefore(const Binding& a, const Binding& b) {
            const auto key = [](const Binding& binding) {
                return Array<uintptr_t, 5>{reinterpret_cast<uintptr_t>(binding.texture), reinterpret_cast<uintptr_t>(binding.normalMap), reinterpret_cast<uintptr_t>(binding.metallicRoughnessMap),
                                           PackedWraps(binding.wraps), static_cast<uintptr_t>(binding.blend)};
            };
            return key(a) < key(b);
        }

        bool IsFinite(const Vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

        /// The rows of the inverse of the affine @p model, false for a box of no volume or of no finite place
        bool InvertBox(const Mat4& model, Array<Vec4, 3>& toLocal) {
            const Vec3 x = model.Column(0).XYZ();
            const Vec3 y = model.Column(1).XYZ();
            const Vec3 z = model.Column(2).XYZ();
            const Vec3 place = model.Column(3).XYZ();
            const float determinant = Dot(x, Cross(y, z));
            // A NaN fails the comparison, as a side of no length does
            if (!(std::abs(determinant) > kMinVolumeShare * x.Length() * y.Length() * z.Length())) {
                return false;
            }
            const Array<Vec3, 3> rows{Cross(y, z) / determinant, Cross(z, x) / determinant, Cross(x, y) / determinant};
            for (size_t i = 0; i < rows.size(); ++i) {
                const float translation = -Dot(rows[i], place);
                if (!IsFinite(rows[i]) || !std::isfinite(translation)) {
                    return false;
                }
                toLocal[i] = Vec4(rows[i], translation);
            }
            return true;
        }

        bool IsWithin(const Aabb& box, const Vec3& from, float distance) {
            const Vec3 nearest{std::clamp(from.x, box.min.x, box.max.x), std::clamp(from.y, box.min.y, box.max.y), std::clamp(from.z, box.min.z, box.max.z)};
            return (nearest - from).LengthSquared() <= distance * distance;
        }

        bool HasDrawDistance(const Decal& decal) {
            return decal.drawDistance > 0.0f && std::isfinite(decal.drawDistance);
        }

        float CosineOfFade(float angle, float otherwise) {
            return std::cos(std::clamp(std::isfinite(angle) ? angle : otherwise, 0.0f, std::numbers::pi_v<float>));
        }

        Vec4 FadeOf(const Decal& decal) {
            const float start = CosineOfFade(decal.angleFadeStart, kDefaultDecalAngleFadeStart);
            const float end = CosineOfFade(decal.angleFadeEnd, kDefaultDecalAngleFadeEnd);
            const float angleSlope = start > end ? std::min(1.0f / (start - end), kHardCut) : kHardCut;
            if (!HasDrawDistance(decal)) {
                return {end, angleSlope, kNoDistanceLimit, 1.0f};
            }
            const float distanceSlope = decal.fadeRange > 0.0f ? std::min(1.0f / decal.fadeRange, kHardCut) : kHardCut;
            return {end, angleSlope, decal.drawDistance, distanceSlope};
        }

    }  // namespace

    void DecalBatches::Sort(Span<const Decal> decals) {
        // Equal groups are brought together to learn where each appears first, then put in that order
        eastl::sort(_entries.begin(), _entries.end(), [decals](const Entry& a, const Entry& b) {
            if (a.order != b.order) {
                return a.order < b.order;
            }
            const Binding first = BindingOf(decals[a.index]);
            const Binding second = BindingOf(decals[b.index]);
            if (first != second) {
                return IsBefore(first, second);
            }
            return a.index < b.index;
        });
        for (size_t i = 0; i < _entries.size(); ++i) {
            Entry& entry = _entries[i];
            const bool continues = i > 0 && _entries[i - 1].order == entry.order && BindingOf(decals[_entries[i - 1].index]) == BindingOf(decals[entry.index]);
            entry.groupFirst = continues ? _entries[i - 1].groupFirst : entry.index;
        }
        eastl::sort(_entries.begin(), _entries.end(), [](const Entry& a, const Entry& b) {
            if (a.order != b.order) {
                return a.order < b.order;
            }
            if (a.groupFirst != b.groupFirst) {
                return a.groupFirst < b.groupFirst;
            }
            return a.index < b.index;
        });
    }

    void DecalBatches::Build(Span<const Decal> decals, const Optional<Frustum>& view, const Vec3& eye, LocalLightSelection* lights) {
        _entries.clear();
        _instances.clear();
        _draws.clear();
        if (decals.empty()) {
            return;
        }
        BE_PROFILE_SCOPE("DecalBatches::Build");
        for (uint32_t index = 0; index < decals.size(); ++index) {
            const Decal& decal = decals[index];
            Entry entry{.order = decal.order, .index = index};
            if (!InvertBox(decal.model, entry.toLocal)) {
                continue;
            }
            const CenterExtents box = TransformCenterExtents(decal.model, CenterExtents{{}, {kHalfSide, kHalfSide, kHalfSide}});
            entry.bounds = {box.center - box.half, box.center + box.half};
            if ((view && !view->Intersects(entry.bounds)) || (HasDrawDistance(decal) && !IsWithin(entry.bounds, eye, decal.drawDistance))) {
                continue;
            }
            _entries.push_back(entry);
        }
        Sort(decals);

        const bool lit = lights != nullptr && !lights->PictureLights().empty();
        // The capacity of `_entries`, which grows in steps: a later frame may cut the same decals into more draws
        _instances.reserve(_entries.capacity());
        _draws.reserve(_entries.capacity());
        for (const Entry& entry : _entries) {
            const Decal& decal = decals[entry.index];
            const Material& material = decal.material;
            const Binding binding = BindingOf(decal);
            const bool continues = !_draws.empty() && binding == Binding{_draws.back().texture, _draws.back().normalMap, _draws.back().metallicRoughnessMap, _draws.back().wraps, _draws.back().blend};
            if (!continues) {
                _draws.push_back(DecalDraw{binding.texture, binding.normalMap, binding.metallicRoughnessMap, binding.wraps, binding.blend, static_cast<uint32_t>(_instances.size()), 0});
            }
            ++_draws.back().instanceCount;

            DecalInstanceData data;
            data.toLocal = entry.toLocal;
            const Color& tint = material.tint;
            data.tint = Vec4{_srgbToLinear[tint.r], _srgbToLinear[tint.g], _srgbToLinear[tint.b], static_cast<float>(tint.a) / Details::kByteMax};
            data.uvRect = Vec4{material.uvRect.x, material.uvRect.y, material.uvRect.w, material.uvRect.h};
            // A scale of 0 over the white texture, which stands in for a missing normal map, leaves the surface as it is
            data.surface = Vec4{material.metallic, material.roughness, std::max(material.alphaCutoff, 0.0f), material.normalMap ? material.normalScale : 0.0f};
            data.fade = FadeOf(decal);
            if (lit) {
                const ObjectLights chosen = lights->ChooseForBox(entry.bounds);
                data.lights = chosen.indices;
                data.extra.x = static_cast<float>(chosen.count);
            }
            _instances.push_back(data);
        }
    }

}  // namespace BECore
