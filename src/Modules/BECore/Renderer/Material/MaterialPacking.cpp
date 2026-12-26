#include "MaterialPacking.h"

#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    namespace {

        constexpr uint32_t kColorChannels = 3;

        /// The item of @p items called @p name, null when none is
        template <typename TItem>
        const TItem* FindByName(const Vector<TItem>& items, StringView name) {
            for (const TItem& item : items) {
                if (item.name.ToStringView() == name) {
                    return &item;
                }
            }
            return nullptr;
        }

        ShaderReflection MakeLitSurfaceReflection() {
            constexpr uint32_t kTintOffset = 0;
            constexpr uint32_t kNormalScaleOffset = 16;
            constexpr uint32_t kAlphaCutoffOffset = 20;
            constexpr uint32_t kMetallicOffset = 24;
            constexpr uint32_t kRoughnessOffset = 28;
            constexpr uint32_t kEmissiveOffset = 32;
            constexpr uint32_t kOcclusionStrengthOffset = 44;
            constexpr uint32_t kTranslucencyOffset = 48;
            constexpr uint32_t kBlockBytes = 64;

            ShaderReflection lit;
            lit.drawConstantsSize = kBlockBytes;
            lit.parameters = {
                {.name = String(kTintParameter), .offset = kTintOffset, .components = 4, .defaultValue = {1.0f, 1.0f, 1.0f, 1.0f}, .color = true},
                {.name = String(kNormalScaleParameter), .offset = kNormalScaleOffset, .components = 1, .defaultValue = {1.0f}},
                {.name = String(kAlphaCutoffParameter), .offset = kAlphaCutoffOffset, .components = 1},
                {.name = String(kMetallicFactorParameter), .offset = kMetallicOffset, .components = 1},
                {.name = String(kRoughnessFactorParameter), .offset = kRoughnessOffset, .components = 1, .defaultValue = {1.0f}},
                {.name = String(kEmissiveFactorParameter), .offset = kEmissiveOffset, .components = 3},
                {.name = String(kOcclusionStrengthParameter), .offset = kOcclusionStrengthOffset, .components = 1, .defaultValue = {1.0f}},
                {.name = String(kTranslucencyParameter), .offset = kTranslucencyOffset, .components = 1},
            };
            lit.textureNames = {String(SurfaceTextureNames::baseColor.View()), String(SurfaceTextureNames::normalMap.View()), String(SurfaceTextureNames::metallicRoughnessMap.View()),
                                String(SurfaceTextureNames::occlusionMap.View()), String(SurfaceTextureNames::emissiveMap.View())};
            lit.textureSlots = static_cast<uint32_t>(lit.textureNames.size());
            return lit;
        }

    }  // namespace

    void WriteParameter(const ShaderParameter& parameter, Array<float, 4> values, PackedMaterial& packed) {
        if (parameter.color) {
            for (uint32_t channel = 0; channel < std::min(parameter.components, kColorChannels); ++channel) {
                values[channel] = SrgbUnitToLinear(values[channel]);
            }
        }
        const size_t bytes = std::min<size_t>(parameter.components, values.size()) * sizeof(float);
        ASSERT(parameter.offset + bytes <= packed.constants.size(), "a parameter lies outside the draw block");
        if (parameter.offset + bytes <= packed.constants.size()) {
            std::memcpy(packed.constants.data() + parameter.offset, values.data(), bytes);
        }
    }

    Array<float, 4> ReadParameter(const ShaderParameter& parameter, const PackedMaterial& packed) {
        Array<float, 4> values{};
        const size_t bytes = std::min<size_t>(parameter.components, values.size()) * sizeof(float);
        if (parameter.offset + bytes <= packed.constants.size()) {
            std::memcpy(values.data(), packed.constants.data() + parameter.offset, bytes);
        }
        return values;
    }

    PackedMaterial PackMaterial(const MaterialAsset& asset, const ShaderReflection& shader) {
        PackedMaterial packed;
        packed.constantsSize = std::min(shader.drawConstantsSize, kMaxDrawConstantsBytes);
        for (const ShaderParameter& parameter : shader.parameters) {
            Array<float, 4> values = parameter.defaultValue;
            if (const MaterialParameter* set = FindByName(asset.parameters, parameter.name)) {
                values = {set->x, set->y, set->z, set->w};
            }
            WriteParameter(parameter, values, packed);
        }
        for (size_t slot = 0; slot < std::min(shader.textureNames.size(), packed.textures.size()); ++slot) {
            if (const MaterialTexture* set = FindByName(asset.textures, shader.textureNames[slot])) {
                packed.textures[slot] = *set;
            }
        }

        for (const MaterialParameter& value : asset.parameters) {
            const bool known = std::ranges::any_of(shader.parameters, [&](const ShaderParameter& parameter) { return StringView(parameter.name) == value.name.ToStringView(); });
            if (!known) {
                packed.findings.push_back(Format("the shader has no parameter '{}'", value.name.ToStringView()));
            }
        }
        for (const MaterialTexture& texture : asset.textures) {
            const bool known = std::ranges::any_of(shader.textureNames, [&](const String& name) { return StringView(name) == texture.name.ToStringView(); });
            if (!known) {
                packed.findings.push_back(Format("the shader has no texture '{}'", texture.name.ToStringView()));
            }
        }
        return packed;
    }

    const ShaderReflection& LitSurfaceReflection() {
        static const ShaderReflection lit = MakeLitSurfaceReflection();
        return lit;
    }

}  // namespace BECore
