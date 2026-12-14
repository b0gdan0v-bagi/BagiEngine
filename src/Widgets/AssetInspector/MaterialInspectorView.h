#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Renderer/Material/MaterialEdits.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class MaterialDocument;

    /**
     * @brief What the material window shows, made from the document only when its revision or that of the shaders moves, so a steady frame reads and
     * builds nothing
     */
    class MaterialInspectorView {
    public:
        /// Makes the view again when the document's revision or the shaders' moved or after Invalidate(); true when it did. Reads no file
        bool Sync(const MaterialDocument& document);

        void Invalidate() {
            _revision = std::nullopt;
        }

        /// The revision of the document the view was made from
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision.value_or(0);
        }

        [[nodiscard]] const MaterialAsset& GetAsset() const {
            return _asset;
        }

        [[nodiscard]] const Vector<MaterialEdits::ParameterRow>& GetParameters() const {
            return _parameters;
        }

        /// The values of the row @p index for a widget to change: what it holds while the change is not yet written
        [[nodiscard]] MaterialParameter& EditParameter(size_t index) {
            return _parameters[index].values;
        }

        [[nodiscard]] const Vector<MaterialEdits::TextureRow>& GetTextures() const {
            return _textures;
        }

        /// The shaders to offer: every name the document takes but the other members of a surface shader's family, which a material never names
        [[nodiscard]] const Vector<ShaderId>& GetShaderNames() const {
            return _shaderNames;
        }

        /// Why the asset's shader has no interface; empty while it has one
        [[nodiscard]] StringView GetShaderError() const {
            return _shaderError;
        }

    private:
        Optional<uint64_t> _revision;
        uint64_t _shaderRevision = 0;
        MaterialAsset _asset;
        Vector<MaterialEdits::ParameterRow> _parameters;
        Vector<MaterialEdits::TextureRow> _textures;
        Vector<ShaderId> _shaderNames;
        String _shaderError;
    };

}  // namespace BECore
