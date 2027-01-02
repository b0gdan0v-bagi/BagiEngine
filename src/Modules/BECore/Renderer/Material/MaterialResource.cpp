#include "MaterialResource.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Events/RenderEvents.h>
#include <Generated/MaterialResource.gen.hpp>

namespace BECore {

    namespace {

        constexpr uint32_t kByteMaxValue = 255;

        /// Two colour bytes as fractions of 255, multiplied and rounded; multiplying sRGB values is multiplying the linear ones, up to the dark end
        uint8_t MultiplyBytes(uint8_t a, uint8_t b) {
            return static_cast<uint8_t>((uint32_t{a} * b + kByteMaxValue / 2) / kByteMaxValue);
        }

        /// What the picture of the slot @p name holds: the surface maps of these names are numbers, in any shader's material
        TexelContent ContentOfSlot(PoolString name) {
            const bool data = name == SurfaceTextureNames::normalMap || name == SurfaceTextureNames::metallicRoughnessMap || name == SurfaceTextureNames::occlusionMap;
            return data ? TexelContent::Data : TexelContent::Color;
        }

    }  // namespace

    ResourceState MaterialResource::GetState() const {
        return _state;
    }

    PoolString MaterialResource::GetPath() const {
        return _path;
    }

    uint64_t MaterialResource::GetMemoryUsage() const {
        return sizeof(*this) + _asset.parameters.capacity() * sizeof(MaterialParameter) + _asset.textures.capacity() * sizeof(MaterialTexture) + _pictures.capacity() * sizeof(NamedPicture) +
               _written.capacity() * sizeof(WrittenValue);
    }

    PoolString MaterialResource::GetTypeName() const {
        return "MaterialResource"_intern;
    }

    void MaterialResource::CollectAssets(Vector<PoolString>& assets) const {
        const TextureLibrary& library = CoreManager::GetTextureLibrary();
        for (const MaterialTexture& texture : _asset.textures) {
            assets.push_back(TextureKeyOf(library.FindTexturePath(texture.spriteId, texture.texturePath), ContentOfSlot(texture.name)));
        }
    }

    IntrusivePtr<MaterialResource> MaterialResource::Create(PoolString path, MaterialAsset asset) {
        IntrusivePtr<MaterialResource> resource = New<MaterialResource>();
        resource->SetLoaded(path, std::move(asset));
        return resource;
    }

    void MaterialResource::SetLoaded(PoolString path, MaterialAsset asset) {
        _path = path;
        _asset = std::move(asset);
        _state = ResourceState::Loaded;
    }

    void MaterialResource::SetFailed(PoolString path) {
        _path = path;
        _state = ResourceState::Failed;
    }

    void MaterialResource::SetTexture(PoolString name, IntrusivePtr<ITexture> texture, TextureWrapping wrap) {
        ASSERT(!_prepared, "a texture is given before the material is prepared");
        _pictures.push_back({name, {ResourceHandle<ITexture>(std::move(texture))}, wrap, true});
    }

    const ShaderReflection& MaterialResource::Interface() const {
        return _shader.Empty() ? LitSurfaceReflection() : _reflection;
    }

    void MaterialResource::ResolveShader() {
        _spriteMisfit.reset();
        _isSpriteMisfitSaid = false;
        if (_asset.shader.Empty()) {
            return;
        }
        ShaderLibrary& library = CoreManager::GetShaderLibrary();
        if (const CompiledShader* const compiled = library.Resolve(_asset.shader)) {
            _shader = _asset.shader;
            _reflection = compiled->reflection;
        } else if (library.Knows(_asset.shader)) {
            // The library has said why, as an error
            LOG_WARNING("Material '{}': the shader '{}' does not build, it draws as the lit surface", _path.ToStringView(), _asset.shader.ToStringView());
        } else {
            LOG_ERROR("Material '{}': no layer has the shader '{}', it draws as the lit surface", _path.ToStringView(), _asset.shader.ToStringView());
        }
    }

    void MaterialResource::LoadTextures() {
        for (const MaterialTexture& slot : _packed.textures) {
            if (slot.name.Empty() || FindPicturePlace(slot.name)) {
                continue;
            }
            const String owner = Format("Material '{}'", _path.ToStringView());
            const TextureWrapping wrap = slot.spriteId.Empty() ? TextureWrapping{slot.wrapU, slot.wrapV} : TextureWrapping{};
            _pictures.push_back({slot.name, LoadSurfacePicture(slot.spriteId, slot.texturePath, owner, ContentOfSlot(slot.name)), wrap});
        }
    }

    void MaterialResource::Prepare() {
        if (_prepared || _state != ResourceState::Loaded) {
            return;
        }
        _prepared = true;
        FollowShader();
        ResolveShader();
        Pack();
        LoadTextures();
        RefreshSurface();
    }

    bool MaterialResource::FitsSprite() {
        Prepare();
        if (!_prepared) {
            return false;
        }
        if (!_spriteMisfit) {
            _spriteMisfit = FindSpriteMisfit();
        }
        return _spriteMisfit->empty();
    }

    bool MaterialResource::PrepareForSprite() {
        if (FitsSprite()) {
            return true;
        }
        if (_prepared && !_isSpriteMisfitSaid) {
            LOG_WARNING("Material '{}': no sprite shader, sprites draw without the material: {}", _path.ToStringView(), *_spriteMisfit);
            _isSpriteMisfitSaid = true;
        }
        return false;
    }

    String MaterialResource::FindSpriteMisfit() const {
        if (_shader.Empty()) {
            return String("it has no shader of its own that builds");
        }
        const PipelineDesc desc = GpuPainter2D::MakeSpritePipelineDesc(_shader, _asset.blend, _reflection.drawConstantsSize);
        if (const GpuValidation fits = ValidatePipelineShader(desc, _reflection.ToInterface()); !fits) {
            return Format("'{}' does not fit: {}", _shader.ToStringView(), fits.error());
        }
        return {};
    }

    void MaterialResource::FollowShader() {
        if (!_followsShader && !_asset.shader.Empty()) {
            Subscribe<RenderEvents::ShaderReplacedEvent, &MaterialResource::OnShaderReplaced>(this);
            _followsShader = true;
        }
    }

    void MaterialResource::OnShaderReplaced(const RenderEvents::ShaderReplacedEvent& event) {
        // The block is that of the family's base shader, whatever its other members say
        if (event.shader != _asset.shader) {
            return;
        }
        ResolveShader();
        Pack();
        for (const WrittenValue& written : _written) {
            if (const ShaderParameter* const parameter = FindParameter(written.name.ToStringView())) {
                WriteParameter(*parameter, written.values, _packed);
            }
        }
        ReloadTextures();
        RefreshSurface();
    }

    void MaterialResource::Pack() {
        // Room for a write of every parameter, also of the names a replaced shader brought: SetParameter() must not allocate in a warm frame
        _written.reserve(_written.size() + Interface().parameters.size());
        if (_shader.Empty() && !_asset.shader.Empty()) {
            // The values were written for a shader that is not there: the lit surface takes the textures alone
            MaterialAsset texturesAlone;
            texturesAlone.textures = _asset.textures;
            _packed = PackMaterial(texturesAlone, LitSurfaceReflection());
            return;
        }
        const Vector<String> said = std::move(_packed.findings);
        _packed = PackMaterial(_asset, Interface());
        for (const String& finding : _packed.findings) {
            if (std::ranges::find(said, finding) == said.end()) {
                LOG_WARNING("Material '{}': {}", _path.ToStringView(), finding);
            }
        }
    }

    void MaterialResource::Reload(MaterialAsset asset) {
        if (_state == ResourceState::Loaded && asset == _asset) {
            return;
        }
        const bool newShader = asset.shader != _asset.shader;
        const bool newTextures = newShader || asset.textures != _asset.textures;
        _asset = std::move(asset);
        _state = ResourceState::Loaded;
        _written.clear();
        if (!_prepared) {
            return;
        }
        if (newShader) {
            FollowShader();
            _shader = {};
            _reflection = {};
            _packed.findings.clear();
            ResolveShader();
        }
        Pack();
        if (newTextures) {
            ReloadTextures();
        }
        RefreshSurface();
    }

    void MaterialResource::ReloadTextures() {
        // The resource cache keeps what is let go here, so a draw recorded this frame still has its texture
        eastl::erase_if(_pictures, [](const NamedPicture& named) { return !named.given; });
        LoadTextures();
    }

    Optional<size_t> MaterialResource::FindPicturePlace(PoolString name) const {
        for (size_t place = 0; place < _pictures.size(); ++place) {
            if (_pictures[place].name == name) {
                return place;
            }
        }
        return {};
    }

    ITexture* MaterialResource::FindTexture(PoolString name) const {
        const NamedPicture* const named = PictureAt(FindPicturePlace(name));
        return named != nullptr ? named->picture.texture.Get() : nullptr;
    }

    TextureWrapping MaterialResource::FindWrapping(PoolString name) const {
        const NamedPicture* const named = PictureAt(FindPicturePlace(name));
        return named != nullptr ? named->wrap : TextureWrapping{};
    }

    const ShaderParameter* MaterialResource::FindParameter(StringView name) const {
        for (const ShaderParameter& parameter : Interface().parameters) {
            if (StringView(parameter.name) == name) {
                return &parameter;
            }
        }
        return nullptr;
    }

    Array<float, 4> MaterialResource::ReadValue(StringView name) const {
        const ShaderParameter* const parameter = FindParameter(name);
        return parameter != nullptr ? ReadParameter(*parameter, _packed) : Array<float, 4>{};
    }

    bool MaterialResource::SetParameter(PoolString name, const Array<float, 4>& value) {
        Prepare();
        if (!_prepared) {
            return false;
        }
        const ShaderParameter* const parameter = FindParameter(name.ToStringView());
        if (parameter == nullptr) {
            return false;
        }
        WriteParameter(*parameter, value, _packed);
        const auto written = std::ranges::find(_written, name, &WrittenValue::name);
        if (written != _written.end()) {
            written->values = value;
        } else {
            _written.push_back({name, value});
        }
        RefreshSurface();
        return true;
    }

    void MaterialResource::RefreshSurface() {
        _surface.baseColor = FindPicturePlace(SurfaceTextureNames::baseColor);
        _surface.normalMap = FindPicturePlace(SurfaceTextureNames::normalMap);
        _surface.metallicRoughnessMap = FindPicturePlace(SurfaceTextureNames::metallicRoughnessMap);
        _surface.occlusionMap = FindPicturePlace(SurfaceTextureNames::occlusionMap);
        _surface.emissiveMap = FindPicturePlace(SurfaceTextureNames::emissiveMap);
        if (!_shader.Empty()) {
            return;
        }
        const Array<float, 4> tint = ReadValue(kTintParameter);
        const auto alpha = static_cast<uint8_t>(std::clamp(tint[3], 0.0f, 1.0f) * static_cast<float>(kByteMaxValue) + 0.5f);
        _surface.tint = Color{LinearToSrgb(tint[0]), LinearToSrgb(tint[1]), LinearToSrgb(tint[2]), alpha};
        _surface.normalScale = ReadValue(kNormalScaleParameter)[0];
        _surface.alphaCutoff = ReadValue(kAlphaCutoffParameter)[0];
        _surface.metallic = ReadValue(kMetallicFactorParameter)[0];
        _surface.roughness = ReadValue(kRoughnessFactorParameter)[0];
        const Array<float, 4> emissive = ReadValue(kEmissiveFactorParameter);
        _surface.emissive = {emissive[0], emissive[1], emissive[2]};
        _surface.occlusionStrength = ReadValue(kOcclusionStrengthParameter)[0];
        _surface.translucency = ReadValue(kTranslucencyParameter)[0];
    }

    void MaterialResource::Apply(Material& material) {
        Prepare();
        if (!_prepared) {
            return;
        }
        material.asset = this;
        material.doubleSided = material.doubleSided || _asset.cull == CullMode::None;

        const NamedPicture* const base = PictureAt(_surface.baseColor);
        if (!material.texture && base != nullptr && base->picture.texture) {
            material.texture = base->picture.texture.GetPtr();
            material.uvRect = base->picture.uvRect;
            material.wraps.baseColor = base->wrap;
        }
        // One `uvRect` serves every map and the colour wins: a map in another part of its texture would be sampled at the wrong place. Without a
        // colour or a map the surface already has, the first map given sets the rect.
        bool rectIsSet = material.texture || material.normalMap || material.metallicRoughnessMap || material.occlusionMap || material.emissiveMap;
        const auto takeMap = [&](IntrusivePtr<ITexture>& map, TextureWrapping& wrap, Optional<size_t> place) {
            const NamedPicture* const named = PictureAt(place);
            if (map || named == nullptr || !named->picture.texture) {
                return;
            }
            if (!rectIsSet) {
                material.uvRect = named->picture.uvRect;
                rectIsSet = true;
            }
            if (material.uvRect == named->picture.uvRect) {
                map = named->picture.texture.GetPtr();
                wrap = named->wrap;
            }
        };
        takeMap(material.normalMap, material.wraps.normal, _surface.normalMap);
        takeMap(material.metallicRoughnessMap, material.wraps.metallicRoughness, _surface.metallicRoughnessMap);
        takeMap(material.occlusionMap, material.wraps.occlusion, _surface.occlusionMap);
        takeMap(material.emissiveMap, material.wraps.emissive, _surface.emissiveMap);

        // Another shader reads its values from its own block
        if (!_shader.Empty()) {
            return;
        }
        material.tint = Color{MultiplyBytes(material.tint.r, _surface.tint.r), MultiplyBytes(material.tint.g, _surface.tint.g), MultiplyBytes(material.tint.b, _surface.tint.b),
                              MultiplyBytes(material.tint.a, _surface.tint.a)};
        material.normalScale *= _surface.normalScale;
        if (_surface.alphaCutoff > 0.0f) {
            material.alphaCutoff = _surface.alphaCutoff;
        }
        // The material is the content: it replaces the surface's values, and the defaults of the lit surface are those of `Material`
        material.metallic = _surface.metallic;
        material.roughness = _surface.roughness;
        material.emissive = _surface.emissive;
        material.occlusionStrength = _surface.occlusionStrength;
        material.translucency = _surface.translucency;
    }

}  // namespace BECore
