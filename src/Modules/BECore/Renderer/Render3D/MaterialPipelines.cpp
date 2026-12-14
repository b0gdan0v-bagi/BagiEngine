#include "MaterialPipelines.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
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

        PipelineDesc MakeFamilyDesc(bool skinned, bool shadowed) {
            if (skinned) {
                return shadowed ? Renderer3D::MakeSkinnedShadowedLitPipelineDesc() : Renderer3D::MakeSkinnedLitPipelineDesc();
            }
            return shadowed ? Renderer3D::MakeInstancedShadowedLitPipelineDesc() : Renderer3D::MakeInstancedLitPipelineDesc();
        }

        CullMode CullOf(const MaterialResource& material, bool doubleSided) {
            return doubleSided ? CullMode::None : material.GetAsset().cull;
        }

    }  // namespace

    PipelineDesc MaterialPipelines::MakeMemberDesc(ShaderId id) {
        const StringView name = id.ToStringView();
        const auto member = std::ranges::find_if(kMembers, [&](const Member& known) { return name.ends_with(known.suffix); });
        return MakeFamilyDesc(member->skinned, member->shadowed);
    }

    const MaterialPipelines::Entry* MaterialPipelines::Find(const Key& key) const {
        for (const Entry& entry : _entries) {
            if (entry.key == key) {
                return &entry;
            }
        }
        return nullptr;
    }

    MaterialPipelines::Entry MaterialPipelines::MakeOwnShader(IGpuDevice& device, const Key& key) {
        Entry entry{key};
        const bool skinned = key.variant != 0;
        ShaderLibrary& library = CoreManager::GetShaderLibrary();
        for (const Member& member : CandidatesFor(skinned, key.shadowed)) {
            const ShaderId id = member.suffix.empty() ? key.shader : PoolString::Intern(Format("{}{}", key.shader.ToStringView(), member.suffix));
            if (!library.Knows(id)) {
                continue;
            }
            const CompiledShader* const compiled = library.Resolve(id);
            if (compiled == nullptr) {
                return entry;  // the library has said why
            }
            PipelineDesc desc = MakeFamilyDesc(skinned, member.shadowed);
            desc.shader = id;
            desc.debugName = id;
            desc.drawConstantsSize = key.drawConstantsSize;
            desc.cullMode = key.cull;
            desc.blend = key.blend;
            desc.depthTest = key.depthTest;
            desc.depthWrite = key.depthWrite;
            if (const GpuValidation fits = ValidatePipelineShader(desc, compiled->reflection.ToInterface()); !fits) {
                LOG_ERROR("Renderer3D: '{}' is no surface shader, its material draws as the lit surface: {}", id.ToStringView(), fits.error());
                return entry;
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                LOG_ERROR("Renderer3D: the pipeline {} was refused, its material draws as the lit surface: {}", id.ToStringView(), made.error());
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

    LitBinding MaterialPipelines::FindOwnShader(IGpuDevice& device, const MaterialResource& material, bool skinned, bool shadowed, bool doubleSided) {
        const MaterialAsset& asset = material.GetAsset();
        const Key key{.shader = material.GetShader(),
                      .variant = skinned ? 1u : 0u,
                      .shadowed = shadowed,
                      .cull = CullOf(material, doubleSided),
                      .blend = asset.blend,
                      .depthTest = asset.depthTest,
                      .depthWrite = asset.depthWrite,
                      .drawConstantsSize = static_cast<uint32_t>(material.GetConstants().size())};
        const Entry* entry = Find(key);
        if (entry == nullptr) {
            entry = &_entries.emplace_back(MakeOwnShader(device, key));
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
        const Key key{.variant = variant, .shadowed = shadowed, .cull = cull, .blend = asset.blend, .depthTest = asset.depthTest, .depthWrite = asset.depthWrite};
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
