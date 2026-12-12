#include "MaterialEdits.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Reflection/TypedRef.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore::MaterialEdits {

    namespace {

        constexpr StringView kShaderPath = "shader";
        constexpr StringView kParametersPath = "parameters";
        constexpr StringView kTexturesPath = "textures";
        constexpr StringView kTexturePathField = "texturePath";
        constexpr StringView kSpriteIdField = "spriteId";
        constexpr StringView kShadowMapTexture = "shadowMap";

        constexpr uint32_t kMaxComponents = 4;
        constexpr Array<const char*, kMaxComponents> kComponentFields = {"x", "y", "z", "w"};
        constexpr Array<float MaterialParameter::*, kMaxComponents> kComponentMembers = {&MaterialParameter::x, &MaterialParameter::y, &MaterialParameter::z, &MaterialParameter::w};
        constexpr StringView kComponentLetters = "xyzw";
        constexpr StringView kChannelLetters = "rgba";

        std::unexpected<ControlError> Refuse(PropertyErrorCode code, String message) {
            return std::unexpected(MakePropertyControlError({code, std::move(message)}));
        }

        std::unexpected<ControlError> NotFound(StringView path) {
            return Refuse(PropertyErrorCode::not_found, Format("the material has nothing at '{}'", path));
        }

        /// A path split at its names: `parameters.tint.x` has three
        struct Address {
            Vector<PathSegment> names;

            [[nodiscard]] size_t Size() const {
                return names.size();
            }

            [[nodiscard]] StringView operator[](size_t at) const {
                return StringView(names[at].text);
            }
        };

        std::expected<Address, ControlError> ParseAddress(StringView path) {
            std::expected<PropertyPath, PathError> parsed = ParsePropertyPath(path);
            if (!parsed) {
                return Refuse(parsed.error().code, std::move(parsed.error().message));
            }
            if (eastl::any_of(parsed->segments.begin(), parsed->segments.end(), [](const PathSegment& segment) { return segment.kind == PathSegmentKind::Index; })) {
                return NotFound(path);
            }
            return Address{std::move(parsed->segments)};
        }

        bool IsRootField(StringView name) {
            return name == "cull" || name == "blend" || name == "depthTest" || name == "depthWrite";
        }

        Optional<uint32_t> ComponentOf(StringView name) {
            if (name.size() == 1) {
                for (uint32_t at = 0; at < kMaxComponents; ++at) {
                    if (name[0] == kComponentLetters[at] || name[0] == kChannelLetters[at]) {
                        return at;
                    }
                }
            }
            return std::nullopt;
        }

        template <typename TItem>
        auto FindItem(TItem& items, StringView name) {
            return eastl::find_if(items.begin(), items.end(), [name](const auto& item) { return item.name.ToStringView() == name; });
        }

        const ShaderParameter* FindParameter(const ShaderReflection* shader, StringView name) {
            if (shader != nullptr) {
                for (const ShaderParameter& parameter : shader->parameters) {
                    if (StringView(parameter.name) == name) {
                        return &parameter;
                    }
                }
            }
            return nullptr;
        }

        bool HasTexture(const ShaderReflection* shader, StringView name) {
            return shader != nullptr && eastl::any_of(shader->textureNames.begin(), shader->textureNames.end(), [name](const String& texture) { return StringView(texture) == name; });
        }

        /// The item of a parameter the asset does not list yet: the shader's default
        MaterialParameter MakeItem(const ShaderParameter& parameter) {
            MaterialParameter item;
            item.name = PoolString::Intern(parameter.name);
            for (uint32_t at = 0; at < std::min(parameter.components, kMaxComponents); ++at) {
                item.*kComponentMembers[at] = parameter.defaultValue[at];
            }
            return item;
        }

        /// What a parameter is drawn with: its item, else the shader's default; one of the two is there
        MaterialParameter ValuesOf(const MaterialAsset& asset, const ShaderParameter* declared, StringView name) {
            const auto listed = FindItem(asset.parameters, name);
            return listed != asset.parameters.end() ? *listed : MakeItem(*declared);
        }

        /// A parameter as an address names it: of the shader, of the asset or of both
        struct ParameterAt {
            const ShaderParameter* declared = nullptr;
            uint32_t components = kMaxComponents;  ///< all of them for a name the shader does not have
            Optional<uint32_t> component;
        };

        std::expected<ParameterAt, ControlError> FindAt(const MaterialAsset& asset, const ShaderReflection* shader, const Address& address, StringView path) {
            ParameterAt at;
            at.declared = FindParameter(shader, address[1]);
            if (at.declared == nullptr && FindItem(asset.parameters, address[1]) == asset.parameters.end()) {
                return NotFound(path);
            }
            if (at.declared != nullptr) {
                at.components = at.declared->components;
            }
            if (address.Size() == 3) {
                at.component = ComponentOf(address[2]);
                if (!at.component || *at.component >= at.components) {
                    return NotFound(path);
                }
            }
            return at;
        }

        /// Whether `textures.<name>.<field>` names something
        bool IsTextureAt(const MaterialAsset& asset, const ShaderReflection* shader, const Address& address) {
            const StringView name = address[1];
            const bool known = name != kShadowMapTexture && (HasTexture(shader, name) || FindItem(asset.textures, name) != asset.textures.end());
            return known && (address[2] == kTexturePathField || address[2] == kSpriteIdField);
        }

        std::expected<void, ControlError> SetParameterValue(MaterialAsset& asset, const ShaderReflection* shader, const Address& address, StringView path, const PropertyValue& value) {
            const std::expected<ParameterAt, ControlError> at = FindAt(asset, shader, address, path);
            if (!at) {
                return std::unexpected(at.error());
            }
            const auto listed = FindItem(asset.parameters, address[1]);
            if (!at->component) {
                if (const String* const text = std::get_if<String>(&value); text != nullptr && text->empty()) {
                    if (listed != asset.parameters.end()) {
                        asset.parameters.erase(listed);
                    }
                    return {};
                }
                if (at->components != 1) {
                    return Refuse(PropertyErrorCode::not_a_value, Format("'{}' has components: write one of them, or \"\" for the default", path));
                }
            }
            MaterialParameter item = listed != asset.parameters.end() ? *listed : MakeItem(*at->declared);
            if (const auto written = SetClientProperty(TypedRef::Of(item), kComponentFields[at->component.value_or(0)], value, false); !written) {
                return Refuse(written.error().code, Format("'{}': {}", path, written.error().message));
            }
            if (listed != asset.parameters.end()) {
                *listed = item;
            } else {
                asset.parameters.push_back(item);
            }
            return {};
        }

        std::expected<void, ControlError> SetTextureValue(MaterialAsset& asset, const ShaderReflection* shader, const Address& address, StringView path, const PropertyValue& value) {
            if (!IsTextureAt(asset, shader, address)) {
                return NotFound(path);
            }
            const auto listed = FindItem(asset.textures, address[1]);
            MaterialTexture item;
            if (listed != asset.textures.end()) {
                item = *listed;
            } else {
                // The shader's own name, which matched the client's
                item.name = PoolString::Intern(address[1]);
            }
            if (const auto written = SetClientProperty(TypedRef::Of(item), address[2], value, true); !written) {
                return Refuse(written.error().code, Format("'{}': {}", path, written.error().message));
            }
            const bool empty = item.texturePath.Empty() && item.spriteId.Empty();
            if (listed == asset.textures.end()) {
                if (!empty) {
                    asset.textures.push_back(item);
                }
            } else if (empty) {
                asset.textures.erase(listed);
            } else {
                *listed = item;
            }
            return {};
        }

        std::expected<void, ControlError> SetShader(MaterialAsset& asset, Span<const ShaderId> shaderNames, StringView path, const PropertyValue& value) {
            const String* const text = std::get_if<String>(&value);
            if (text == nullptr) {
                return Refuse(PropertyErrorCode::type_mismatch, Format("'{}' takes the name of a shader", path));
            }
            if (text->empty()) {
                asset.shader = {};
                return {};
            }
            const auto found = eastl::find_if(shaderNames.begin(), shaderNames.end(), [text](ShaderId name) { return name.ToStringView() == StringView(*text); });
            if (found == shaderNames.end()) {
                return Refuse(PropertyErrorCode::out_of_range, Format("'{}': there is no shader of that name", path));
            }
            asset.shader = *found;
            return {};
        }

        void WriteParameterEntry(JsonWriter& writer, const MaterialAsset& asset, const ShaderParameter* declared, StringView name, bool unknown) {
            const MaterialParameter values = ValuesOf(asset, declared, name);
            const uint32_t components = declared != nullptr ? declared->components : kMaxComponents;
            writer.BeginObject();
            writer.Member("color", declared != nullptr && declared->color);
            writer.Member("components", components);
            writer.Member("set", FindItem(asset.parameters, name) != asset.parameters.end());
            if (unknown) {
                writer.Member("unknown", true);
            }
            for (uint32_t at = 0; at < std::min(components, kMaxComponents); ++at) {
                writer.Member(kComponentFields[at], values.*kComponentMembers[at]);
            }
            writer.EndObject();
        }

        void WriteTextureEntry(JsonWriter& writer, const MaterialAsset& asset, StringView name, bool unknown) {
            const auto listed = FindItem(asset.textures, name);
            const bool set = listed != asset.textures.end();
            writer.BeginObject();
            writer.Member("set", set);
            writer.Member(kSpriteIdField, set ? listed->spriteId.ToStringView() : StringView());
            writer.Member(kTexturePathField, set ? listed->texturePath.ToStringView() : StringView());
            if (unknown) {
                writer.Member("unknown", true);
            }
            writer.EndObject();
        }

        /// The parameters of the shader, then the names the asset lists besides
        void WriteParameters(JsonWriter& writer, const MaterialAsset& asset, const ShaderReflection* shader) {
            writer.BeginObject();
            if (shader != nullptr) {
                for (const ShaderParameter& parameter : shader->parameters) {
                    writer.Key(parameter.name);
                    WriteParameterEntry(writer, asset, &parameter, parameter.name, false);
                }
            }
            for (const MaterialParameter& item : asset.parameters) {
                if (const StringView name = item.name.ToStringView(); FindParameter(shader, name) == nullptr) {
                    writer.Key(name);
                    WriteParameterEntry(writer, asset, nullptr, name, shader != nullptr);
                }
            }
            writer.EndObject();
        }

        void WriteTextures(JsonWriter& writer, const MaterialAsset& asset, const ShaderReflection* shader) {
            writer.BeginObject();
            if (shader != nullptr) {
                for (const String& name : shader->textureNames) {
                    if (StringView(name) != kShadowMapTexture) {
                        writer.Key(name);
                        WriteTextureEntry(writer, asset, name, false);
                    }
                }
            }
            for (const MaterialTexture& item : asset.textures) {
                if (const StringView name = item.name.ToStringView(); name != kShadowMapTexture && !HasTexture(shader, name)) {
                    writer.Key(name);
                    WriteTextureEntry(writer, asset, name, shader != nullptr);
                }
            }
            writer.EndObject();
        }

        /// Applies to @p into what @p current changed against @p base, name by name
        template <typename TItem>
        void MergeItems(Vector<TItem>& into, const Vector<TItem>& current, const Vector<TItem>& base) {
            for (const TItem& was : base) {
                const StringView name = was.name.ToStringView();
                if (const auto taken = FindItem(into, name); taken != into.end() && FindItem(current, name) == current.end()) {
                    into.erase(taken);
                }
            }
            for (const TItem& now : current) {
                const StringView name = now.name.ToStringView();
                if (const auto was = FindItem(base, name); was != base.end() && *was == now) {
                    continue;
                }
                if (const auto taken = FindItem(into, name); taken != into.end()) {
                    *taken = now;
                } else {
                    into.push_back(now);
                }
            }
        }

        template <typename T>
        void KeepEdit(T& into, const T& current, const T& base) {
            if (current != base) {
                into = current;
            }
        }

    }  // namespace

    std::expected<PropertyValue, ControlError> Get(const MaterialAsset& asset, const ShaderReflection* shader, StringView path) {
        const std::expected<Address, ControlError> address = ParseAddress(path);
        if (!address) {
            return std::unexpected(address.error());
        }
        const StringView first = (*address)[0];
        if (address->Size() == 1) {
            if (first == kShaderPath) {
                return PropertyValue(String(asset.shader.ToStringView()));
            }
            if (IsRootField(first)) {
                const std::expected<PropertyValue, PropertyError> value = GetProperty(TypedRef::Of(asset), path);
                if (!value) {
                    return std::unexpected(MakePropertyControlError(value.error()));
                }
                return *value;
            }
        }
        if (first == kParametersPath && (address->Size() == 2 || address->Size() == 3)) {
            const std::expected<ParameterAt, ControlError> at = FindAt(asset, shader, *address, path);
            if (!at) {
                return std::unexpected(at.error());
            }
            if (!at->component && at->components != 1) {
                return Refuse(PropertyErrorCode::not_a_value, Format("'{}' has components: read one of them", path));
            }
            const MaterialParameter values = ValuesOf(asset, at->declared, (*address)[1]);
            return PropertyValue(static_cast<double>(values.*kComponentMembers[at->component.value_or(0)]));
        }
        if (first == kTexturesPath && address->Size() == 3 && IsTextureAt(asset, shader, *address)) {
            const auto listed = FindItem(asset.textures, (*address)[1]);
            if (listed == asset.textures.end()) {
                return PropertyValue(String());
            }
            const PoolString text = (*address)[2] == kTexturePathField ? listed->texturePath : listed->spriteId;
            return PropertyValue(String(text.ToStringView()));
        }
        if ((first == kParametersPath && address->Size() == 1) || (first == kTexturesPath && address->Size() < 3)) {
            return Refuse(PropertyErrorCode::not_a_value, Format("'{}' is no single value", path));
        }
        return NotFound(path);
    }

    std::expected<void, ControlError> Set(MaterialAsset& asset, const ShaderReflection* shader, Span<const ShaderId> shaderNames, StringView path, const PropertyValue& value) {
        const std::expected<Address, ControlError> address = ParseAddress(path);
        if (!address) {
            return std::unexpected(address.error());
        }
        const StringView first = (*address)[0];
        if (address->Size() == 1) {
            if (first == kShaderPath) {
                return SetShader(asset, shaderNames, path, value);
            }
            if (IsRootField(first)) {
                if (const auto written = SetClientProperty(TypedRef::Of(asset), path, value, false); !written) {
                    return std::unexpected(MakePropertyControlError(written.error()));
                }
                return {};
            }
        }
        if (first == kParametersPath && (address->Size() == 2 || address->Size() == 3)) {
            return SetParameterValue(asset, shader, *address, path, value);
        }
        if (first == kTexturesPath && address->Size() == 3) {
            return SetTextureValue(asset, shader, *address, path, value);
        }
        if ((first == kParametersPath && address->Size() == 1) || (first == kTexturesPath && address->Size() < 3)) {
            return Refuse(PropertyErrorCode::not_a_value, Format("'{}' is no single value", path));
        }
        return NotFound(path);
    }

    std::expected<void, ControlError> WriteSnapshot(const MaterialAsset& asset, const ShaderReflection* shader, StringView shaderError, StringView path, JsonWriter& writer) {
        if (path.empty()) {
            writer.BeginObject();
            writer.Member("blend", EnumUtils<BlendMode>::ToString(asset.blend));
            writer.Member("cull", EnumUtils<CullMode>::ToString(asset.cull));
            writer.Member("depthTest", asset.depthTest);
            writer.Member("depthWrite", asset.depthWrite);
            writer.Key(kParametersPath);
            WriteParameters(writer, asset, shader);
            writer.Member(kShaderPath, asset.shader.ToStringView());
            if (shader == nullptr) {
                writer.Member("shaderError", shaderError);
            }
            writer.Key(kTexturesPath);
            WriteTextures(writer, asset, shader);
            writer.EndObject();
            return {};
        }
        const std::expected<PropertyValue, ControlError> leaf = Get(asset, shader, path);
        if (leaf) {
            WritePropertyValue(writer, *leaf);
            return {};
        }
        if (leaf.error().code != EnumUtils<PropertyErrorCode>::ToString(PropertyErrorCode::not_a_value)) {
            return std::unexpected(leaf.error());
        }
        // `Get` answered not_a_value: the path parses and names a list or an item of one
        const std::expected<Address, ControlError> address = ParseAddress(path);
        const bool parameters = (*address)[0] == kParametersPath;
        if (address->Size() == 1) {
            parameters ? WriteParameters(writer, asset, shader) : WriteTextures(writer, asset, shader);
            return {};
        }
        const StringView name = (*address)[1];
        if (parameters) {
            const ShaderParameter* const declared = FindParameter(shader, name);
            WriteParameterEntry(writer, asset, declared, name, declared == nullptr && shader != nullptr);
            return {};
        }
        const bool listed = FindItem(asset.textures, name) != asset.textures.end();
        if (name == kShadowMapTexture || (!listed && !HasTexture(shader, name))) {
            return NotFound(path);
        }
        WriteTextureEntry(writer, asset, name, shader != nullptr && !HasTexture(shader, name));
        return {};
    }

    MaterialAsset Merge(const MaterialAsset& loaded, const MaterialAsset& current, const MaterialAsset& base) {
        MaterialAsset merged = loaded;
        KeepEdit(merged.shader, current.shader, base.shader);
        KeepEdit(merged.cull, current.cull, base.cull);
        KeepEdit(merged.blend, current.blend, base.blend);
        KeepEdit(merged.depthTest, current.depthTest, base.depthTest);
        KeepEdit(merged.depthWrite, current.depthWrite, base.depthWrite);
        MergeItems(merged.parameters, current.parameters, base.parameters);
        MergeItems(merged.textures, current.textures, base.textures);
        SortItems(merged);
        return merged;
    }

    void SortItems(MaterialAsset& asset) {
        const auto byName = [](const auto& a, const auto& b) { return a.name.ToStringView() < b.name.ToStringView(); };
        eastl::sort(asset.parameters.begin(), asset.parameters.end(), byName);
        eastl::sort(asset.textures.begin(), asset.textures.end(), byName);
    }

}  // namespace BECore::MaterialEdits
