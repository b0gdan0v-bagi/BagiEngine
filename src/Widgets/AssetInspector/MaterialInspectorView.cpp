#include "MaterialInspectorView.h"

#include <BECore/Renderer/Material/MaterialDocument.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        // The other members of a surface shader's family are its name with one of these (Renderer/Material/CLAUDE.md)
        constexpr Array<StringView, 3> kFamilySuffixes = {"Shadowed", "Skinned", "SkinnedShadowed"};

        bool IsFamilyMember(const Vector<ShaderId>& names, ShaderId name) {
            const StringView text = name.ToStringView();
            return eastl::any_of(kFamilySuffixes.begin(), kFamilySuffixes.end(), [&names, text](StringView suffix) {
                if (!text.ends_with(suffix)) {
                    return false;
                }
                const StringView surface = text.substr(0, text.size() - suffix.size());
                return eastl::any_of(names.begin(), names.end(), [surface](ShaderId other) { return other.ToStringView() == surface; });
            });
        }

    }  // namespace

    bool MaterialInspectorView::Sync(const MaterialDocument& document) {
        if (_revision == document.GetRevision() && _shaderRevision == document.GetShaderRevision()) {
            return false;
        }
        _revision = document.GetRevision();
        _shaderRevision = document.GetShaderRevision();
        _asset = document.GetAsset();
        const MaterialDocument::Interface shader = document.FindInterface(_asset);
        _shaderError = shader.error;
        _parameters = MaterialEdits::ListParameters(_asset, shader.shader);
        _textures = MaterialEdits::ListTextures(_asset, shader.shader);
        const Vector<ShaderId> names = document.GetShaderNames();
        _shaderNames.clear();
        for (const ShaderId name : names) {
            if (!IsFamilyMember(names, name)) {
                _shaderNames.push_back(name);
            }
        }
        return true;
    }

}  // namespace BECore
