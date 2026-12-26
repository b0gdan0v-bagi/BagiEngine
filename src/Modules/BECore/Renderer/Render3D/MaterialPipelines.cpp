#include "MaterialPipelines.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    namespace {

        /// A member of a shader family: what its name adds to the material's shader, the mesh it draws and whether it reads the shadow map
        struct Member {
            StringView suffix;
            bool skinned = false;
            bool shadowed = false;
        };

        /// Every member there is, the skinned ones first and then the longer suffix, so that a name is matched by the whole of its suffix
        constexpr Array<Member, 4> kMembers{Member{"SkinnedShadowed", true, true}, Member{"Skinned", true, false}, Member{"Shadowed", false, true}, Member{"", false, false}};
        constexpr size_t kMembersOfAMesh = 2;

        /// The members that may draw a mesh, the first the family has wins; a static mesh needs none of the skinned ones
        Span<const Member> CandidatesFor(bool skinned, bool shadowed) {
            const Span<const Member> members = Span<const Member>(kMembers.data(), kMembers.size()).subspan(skinned ? 0 : kMembersOfAMesh, kMembersOfAMesh);
            return shadowed ? members : members.subspan(1);
        }

        PipelineDesc MakeFamilyDesc(bool skinned, bool shadowed, uint32_t declaredFrameSize) {
            PipelineDesc desc;
            if (skinned) {
                desc = shadowed ? Renderer3D::MakeSkinnedShadowedLitPipelineDesc() : Renderer3D::MakeSkinnedLitPipelineDesc();
            } else {
                desc = shadowed ? Renderer3D::MakeInstancedShadowedLitPipelineDesc() : Renderer3D::MakeInstancedLitPipelineDesc();
            }
            // A surface shader may declare the block without the local lights, or without the camera behind them, or without the environment
            // and the fog behind that, or without the cascades, the wind or the ambient occlusion behind those; the pipeline then binds only that
            // front part
            const uint32_t withoutLights = static_cast<uint32_t>(shadowed ? sizeof(ShadowedFrameConstants) : sizeof(FrameConstants));
            if (declaredFrameSize == withoutLights || declaredFrameSize == kLitFrameBytesWithoutCamera || declaredFrameSize == kLitFrameBytesWithoutEnvironment ||
                declaredFrameSize == kLitFrameBytesWithoutCascades || declaredFrameSize == kLitFrameBytesWithoutWind || declaredFrameSize == kLitFrameBytesWithoutAmbientOcclusion) {
                desc.frameConstantsSize = declaredFrameSize;
            }
            return desc;
        }

        ShaderId MemberId(PoolString family, const Member& member) {
            return member.suffix.empty() ? family : PoolString::Intern(Format("{}{}", family.ToStringView(), member.suffix));
        }

        /// Whether the shader reads the shadow map as one map: it would then take the tiles of the cascades' atlas for one
        bool ReadsOneShadowMap(const ShaderReflection& reflection) {
            const PoolString shadowMap = ShadowTextureNames::shadowMap;
            return reflection.frameConstantsSize < kLitFrameBytesWithoutWind &&
                   std::ranges::any_of(reflection.textureNames, [shadowMap](const String& name) { return name == shadowMap.ToStringView(); });
        }

        constexpr StringView kLitInstead = "its material draws as the lit surface";
        constexpr StringView kTheOneBeforeStays = "the one before stays";

        CullMode CullOf(const MaterialResource& material, bool doubleSided) {
            return doubleSided ? CullMode::None : material.GetAsset().cull;
        }

    }  // namespace

    PipelineDesc MaterialPipelines::MakeMemberDesc(ShaderId id, uint32_t declaredFrameSize) {
        const StringView name = id.ToStringView();
        const auto member = std::ranges::find_if(kMembers, [&](const Member& known) { return name.ends_with(known.suffix); });
        return MakeFamilyDesc(member->skinned, member->shadowed, declaredFrameSize);
    }

    const MaterialPipelines::Entry* MaterialPipelines::Find(const Key& key) const {
        for (const Entry& entry : _entries) {
            if (entry.key == key) {
                return &entry;
            }
        }
        return nullptr;
    }

    MaterialPipelines::Entry MaterialPipelines::MakeOwnShader(IGpuDevice& device, const Key& key, StringView otherwise) {
        Entry entry{key};
        const bool skinned = key.variant != 0;
        ShaderLibrary& library = CoreManager::GetShaderLibrary();
        for (const Member& member : CandidatesFor(skinned, key.shadowed)) {
            const ShaderId id = MemberId(key.shader, member);
            if (!library.Knows(id)) {
                continue;
            }
            const CompiledShader* const compiled = library.Resolve(id);
            if (compiled == nullptr) {
                return entry;  // the library has said why
            }
            if (key.cascaded && member.shadowed && ReadsOneShadowMap(compiled->reflection)) {
                LOG_WARNING("Renderer3D: '{}' declares no shadow cascades in its Frame block and is not used while the light has them; what it draws takes no shadow", id.ToStringView());
                continue;
            }
            PipelineDesc desc = MakeFamilyDesc(skinned, member.shadowed, compiled->reflection.frameConstantsSize);
            desc.shader = id;
            desc.debugName = id;
            desc.drawConstantsSize = key.drawConstantsSize;
            desc.colorFormat = key.format;
            desc.cullMode = key.cull;
            desc.blend = key.blend;
            desc.depthTest = key.depthTest;
            desc.depthWrite = key.depthWrite;
            if (const GpuValidation fits = ValidatePipelineShader(desc, compiled->reflection.ToInterface()); !fits) {
                LOG_ERROR("Renderer3D: '{}' is no surface shader, {}: {}", id.ToStringView(), otherwise, fits.error());
                return entry;
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                LOG_ERROR("Renderer3D: the pipeline {} was refused, {}: {}", id.ToStringView(), otherwise, made.error());
                return entry;
            }
            entry.pipeline = std::move(*made);
            const Vector<String>& names = compiled->reflection.textureNames;
            entry.textureCount = static_cast<uint32_t>(std::min(names.size(), entry.textureNames.size()));
            for (uint32_t slot = 0; slot < entry.textureCount; ++slot) {
                entry.textureNames[slot] = PoolString::Intern(names[slot]);
            }
            return entry;
        }
        return entry;
    }

    void MaterialPipelines::RemakeOwnShader(IGpuDevice& device, Entry& entry, uint64_t seenRevision) {
        const ShaderLibrary& library = CoreManager::GetShaderLibrary();
        // A member that was not there or was not used may serve now, so a change of any of them counts
        const Span<const Member> members = CandidatesFor(entry.key.variant != 0, entry.key.shadowed);
        if (std::ranges::none_of(members, [&](const Member& member) { return library.GetRevision(MemberId(entry.key.shader, member)) > seenRevision; })) {
            return;
        }
        // A material with a block of another size asks under another key, so this one has no user left
        const CompiledShader* const current = library.Find(entry.pipeline->GetDesc().shader);
        if (current != nullptr && current->reflection.drawConstantsSize != entry.key.drawConstantsSize) {
            entry.pipeline = {};
            return;
        }
        Entry made = MakeOwnShader(device, entry.key, kTheOneBeforeStays);
        if (made.pipeline) {
            entry = std::move(made);
        }
    }

    void MaterialPipelines::FollowShaderReplacements(IGpuDevice& device, uint64_t seenRevision) {
        const ShaderLibrary& library = CoreManager::GetShaderLibrary();
        for (Entry& entry : _entries) {
            if (!entry.pipeline) {
                continue;
            }
            if (entry.key.shader.Empty()) {
                RemakeIfShaderReplaced(device, library, seenRevision, entry.pipeline);
            } else {
                RemakeOwnShader(device, entry, seenRevision);
            }
        }
        eastl::erase_if(_entries, [](const Entry& entry) { return !entry.pipeline; });
    }

    LitBinding MaterialPipelines::FindOwnShader(IGpuDevice& device, const MaterialResource& material, bool skinned, bool shadowed, bool cascaded, bool doubleSided, ColorFormat format) {
        const MaterialAsset& asset = material.GetAsset();
        const Key key{.shader = material.GetShader(),
                      .variant = skinned ? 1u : 0u,
                      .shadowed = shadowed,
                      .cascaded = shadowed && cascaded,
                      .format = format,
                      .cull = CullOf(material, doubleSided),
                      .blend = asset.blend,
                      .depthTest = asset.depthTest,
                      .depthWrite = asset.depthWrite,
                      .drawConstantsSize = static_cast<uint32_t>(material.GetConstants().size())};
        const Entry* entry = Find(key);
        if (entry == nullptr) {
            entry = &_entries.emplace_back(MakeOwnShader(device, key, kLitInstead));
        }
        return LitBinding{.pipeline = entry->pipeline.Get(), .textureNames = entry->textureNames, .textureCount = entry->textureCount, .ownShader = entry->pipeline != nullptr};
    }

    IGpuPipeline* MaterialPipelines::FindSurface(IGpuDevice& device, const MaterialResource& material, PipelineDesc desc, size_t variant, bool shadowed, bool doubleSided) {
        const MaterialAsset& asset = material.GetAsset();
        const CullMode cull = CullOf(material, doubleSided);
        const bool ownCull = cull == CullMode::Front;  // the variant of the batch has the two others
        if (!ownCull && asset.blend == desc.blend && asset.depthTest == desc.depthTest && asset.depthWrite == desc.depthWrite) {
            return nullptr;
        }
        const Key key{.variant = variant, .shadowed = shadowed, .format = desc.colorFormat, .cull = cull, .blend = asset.blend, .depthTest = asset.depthTest, .depthWrite = asset.depthWrite};
        if (const Entry* const entry = Find(key)) {
            return entry->pipeline.Get();
        }
        desc.cullMode = cull;
        desc.blend = asset.blend;
        desc.depthTest = asset.depthTest;
        desc.depthWrite = asset.depthWrite;
        std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
        if (!made) {
            LOG_ERROR("Renderer3D: the pipeline {} was refused in the state of a material, which is drawn in the surface's own: {}", desc.shader.ToStringView(), made.error());
            _entries.push_back(Entry{key});
            return nullptr;
        }
        return _entries.emplace_back(Entry{key, std::move(*made)}).pipeline.Get();
    }

}  // namespace BECore
