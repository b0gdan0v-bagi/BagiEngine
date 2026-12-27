#include "ShaderReflection.h"

#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Renderer/Shader/ShaderToolRun.h>

namespace BECore {

    namespace {

        // The keys and values of `slangc -reflection-json`, version 1.1
        constexpr StringView kParameters = "parameters";
        constexpr StringView kEntryPoints = "entryPoints";
        constexpr StringView kBindings = "bindings";
        constexpr StringView kBinding = "binding";
        constexpr StringView kType = "type";
        constexpr StringView kKind = "kind";
        constexpr StringView kName = "name";
        constexpr StringView kIndex = "index";
        constexpr StringView kSpace = "space";
        constexpr StringView kCount = "count";
        constexpr StringView kUsed = "used";
        constexpr StringView kFields = "fields";
        constexpr StringView kBaseShape = "baseShape";
        constexpr StringView kDescriptorTableSlot = "descriptorTableSlot";
        constexpr StringView kPushConstantBuffer = "pushConstantBuffer";
        constexpr StringView kVaryingInput = "varyingInput";
        constexpr StringView kConstantBuffer = "constantBuffer";
        constexpr StringView kResource = "resource";
        constexpr StringView kTexture2D = "texture2D";
        constexpr StringView kTexturePrefix = "texture";
        constexpr StringView kStructuredBuffer = "structuredBuffer";
        constexpr StringView kElementVarLayout = "elementVarLayout";
        constexpr StringView kElementType = "elementType";
        constexpr StringView kElementCount = "elementCount";
        constexpr StringView kRowCount = "rowCount";
        constexpr StringView kColumnCount = "columnCount";
        constexpr StringView kScalarType = "scalarType";
        constexpr StringView kOffset = "offset";
        constexpr StringView kSize = "size";
        constexpr StringView kUniform = "uniform";
        constexpr StringView kStruct = "struct";
        constexpr StringView kScalar = "scalar";
        constexpr StringView kVector = "vector";
        constexpr StringView kMatrix = "matrix";
        constexpr StringView kArray = "array";
        constexpr StringView kFloat32 = "float32";
        constexpr StringView kInt32 = "int32";
        constexpr StringView kUint32 = "uint32";

        constexpr uint32_t kWordBytes = 4;
        /// What a `float3`, a `float4` and a column of a matrix take and align to
        constexpr uint32_t kRegisterBytes = 16;
        constexpr uint32_t kMatrixSide = 4;
        constexpr uint32_t kMinColorComponents = 3;

        /// `BAGI_TEXTURE(slot)` is index 0 of the space after the frame's (`config/shaders/ShaderBindings.slangh`)
        constexpr int64_t kFirstTextureSpace = 1;
        /// `BAGI_SCREEN_TEXTURE(slot)` is this index of the frame's space
        constexpr uint32_t kScreenTextureIndex = 2;

        /// How deep a vertex input struct may nest; slangc flattens what a shader declares in practice, and a document that goes deeper is not one
        constexpr uint32_t kMaxInputNesting = 8;

        /// One reflection document: its tape, and the reads that refuse in words that name the document and the key
        class Document {
        public:
            explicit Document(StringView label) : _label(label) {}
            Document(const Document&) = delete;
            Document& operator=(const Document&) = delete;

            [[nodiscard]] std::expected<void, String> Open(StringView text, StringView stage) {
                if (const auto parsed = _tape.Parse(text); !parsed) {
                    return Refuse(Format("{} at offset {}", parsed.error().message, parsed.error().offset));
                }
                const JsonView root(_tape, 0);
                const auto parameters = NeedArray(root, kParameters, "the document");
                if (!parameters) {
                    return std::unexpected(parameters.error());
                }
                const auto entryPoints = NeedArray(root, kEntryPoints, "the document");
                if (!entryPoints) {
                    return std::unexpected(entryPoints.error());
                }
                for (const JsonView entry : entryPoints->Items()) {
                    _entry = entry;
                    break;
                }
                if (!_entry.IsObject()) {
                    return Refuse(Format("'{}' holds no entry point", kEntryPoints));
                }
                const auto entryStage = Need(_entry, "stage", "the entry point");
                if (!entryStage) {
                    return std::unexpected(entryStage.error());
                }
                if (!entryStage->TextEquals(stage)) {
                    return Refuse(Format("the entry point is not a {} entry", stage));
                }
                _parameters = *parameters;
                return {};
            }

            /// The global parameters of the shader
            [[nodiscard]] JsonView Parameters() const {
                return _parameters;
            }
            [[nodiscard]] JsonView Entry() const {
                return _entry;
            }

            [[nodiscard]] std::unexpected<String> Refuse(const String& message) const {
                return std::unexpected(Format("{}: {}", _label, message));
            }

            [[nodiscard]] std::expected<JsonView, String> Need(JsonView object, StringView key, StringView what) const {
                if (!object.IsObject()) {
                    return Refuse(Format("{} is not an object", what));
                }
                const Optional<JsonView> value = object.Find(key);
                if (!value) {
                    return Refuse(Format("{} lacks '{}'", what, key));
                }
                return *value;
            }

            [[nodiscard]] std::expected<JsonView, String> NeedArray(JsonView object, StringView key, StringView what) const {
                const auto value = Need(object, key, what);
                if (value && !value->IsArray()) {
                    return Refuse(Format("'{}' of {} is not an array", key, what));
                }
                return value;
            }

            /// An integer member of @p object that fits 32 bits and is not negative
            [[nodiscard]] std::expected<uint32_t, String> NeedU32(JsonView object, StringView key, StringView what) const {
                const auto value = Need(object, key, what);
                if (!value) {
                    return std::unexpected(value.error());
                }
                const Optional<uint64_t> number = value->AsUint64();
                if (!number || *number > std::numeric_limits<uint32_t>::max()) {
                    return Refuse(Format("'{}' of {} is not an unsigned 32-bit integer", key, what));
                }
                return static_cast<uint32_t>(*number);
            }

            /// A member that may be absent, which then reads as @p fallback; present and not an unsigned 32-bit integer is a refusal
            [[nodiscard]] std::expected<uint32_t, String> MaybeU32(JsonView object, StringView key, StringView what, uint32_t fallback) const {
                if (object.IsObject() && !object.Find(key)) {
                    return fallback;
                }
                return NeedU32(object, key, what);
            }

            [[nodiscard]] static bool KindIs(JsonView object, StringView expected) {
                const Optional<JsonView> kind = object.IsObject() ? object.Find(kKind) : std::nullopt;
                return kind && kind->TextEquals(expected);
            }

        private:
            StringView _label;
            JsonTape _tape;
            JsonView _parameters;
            JsonView _entry;
        };

        bool IsUsed(JsonView binding) {
            const Optional<JsonView> used = binding.IsObject() ? binding.Find(kUsed) : std::nullopt;
            if (!used) {
                return false;
            }
            if (const Optional<int64_t> number = used->AsInt64()) {
                return *number != 0;
            }
            return used->AsBool().value_or(false);
        }

        /// The parameter of the global scope that @p name names
        Optional<JsonView> FindParameter(JsonView parameters, StringView name) {
            for (const JsonView parameter : parameters.Items()) {
                const Optional<JsonView> parameterName = parameter.IsObject() ? parameter.Find(kName) : std::nullopt;
                if (parameterName && parameterName->TextEquals(name)) {
                    return parameter;
                }
            }
            return std::nullopt;
        }

        constexpr uint32_t AlignUp(uint32_t value, uint32_t alignment) {
            return (value + alignment - 1) / alignment * alignment;
        }

        /// The layout of the members of the constant buffer @p parameter declares
        std::expected<JsonView, String> ElementLayout(const Document& document, JsonView parameter, StringView what) {
            const auto type = document.Need(parameter, kType, what);
            if (!type) {
                return std::unexpected(type.error());
            }
            return document.Need(*type, kElementVarLayout, what);
        }

        /// The size in bytes of a constant buffer whose members are laid out as @p layout
        std::expected<uint32_t, String> ConstantBufferSize(const Document& document, JsonView layout, StringView what) {
            const auto binding = document.Need(layout, kBinding, what);
            if (!binding) {
                return std::unexpected(binding.error());
            }
            return document.NeedU32(*binding, kSize, what);
        }

        /// What a field of a constant block aligns to and takes in every form: std430 (Vulkan), std140 (SDL GPU, GLSL ES) and Metal's own
        struct FieldLayout {
            uint32_t alignment = 0;
            uint32_t size = 0;
        };

        /// Whether the scalar @p type is four bytes in every form; a bool and a half are not
        bool IsWord(JsonView type) {
            const Optional<JsonView> scalar = type.IsObject() ? type.Find(kScalarType) : std::nullopt;
            return scalar && (scalar->TextEquals(kFloat32) || scalar->TextEquals(kInt32) || scalar->TextEquals(kUint32));
        }

        /// The layout of a scalar, vector or matrix field, or nothing when the forms differ on it (or this code does not know that they agree)
        std::expected<Optional<FieldLayout>, String> ValueLayout(const Document& document, JsonView type) {
            constexpr StringView kWhat = "the type of a draw block field";
            if (Document::KindIs(type, kScalar)) {
                return IsWord(type) ? Optional<FieldLayout>(FieldLayout{kWordBytes, kWordBytes}) : std::nullopt;
            }
            const bool isVector = Document::KindIs(type, kVector);
            if (!isVector && !Document::KindIs(type, kMatrix)) {
                return Optional<FieldLayout>();
            }
            const auto element = document.Need(type, kElementType, kWhat);
            if (!element) {
                return std::unexpected(element.error());
            }
            if (!IsWord(*element)) {
                return Optional<FieldLayout>();
            }
            if (isVector) {
                const auto count = document.NeedU32(type, kElementCount, kWhat);
                if (!count) {
                    return std::unexpected(count.error());
                }
                // Metal gives a float3 the 16 bytes of a float4, so whatever shares them elsewhere lies further there
                const uint32_t bytes = *count <= 2 ? *count * kWordBytes : kRegisterBytes;
                return Optional<FieldLayout>(FieldLayout{bytes, bytes});
            }
            const auto rows = document.NeedU32(type, kRowCount, kWhat);
            const auto columns = document.NeedU32(type, kColumnCount, kWhat);
            if (!rows || !columns) {
                return std::unexpected(rows ? columns.error() : rows.error());
            }
            if (*rows != kMatrixSide || *columns != kMatrixSide) {
                return Optional<FieldLayout>();
            }
            return Optional<FieldLayout>(FieldLayout{kRegisterBytes, kMatrixSide * kRegisterBytes});
        }

        /// `ValueLayout`, and an array of elements of whole registers: a smaller stride is 16 in std140 alone
        std::expected<Optional<FieldLayout>, String> SharedLayout(const Document& document, JsonView type) {
            if (!Document::KindIs(type, kArray)) {
                return ValueLayout(document, type);
            }
            constexpr StringView kWhat = "an array of the draw block";
            const auto element = document.Need(type, kElementType, kWhat);
            const auto count = document.NeedU32(type, kElementCount, kWhat);
            if (!element || !count) {
                return std::unexpected(element ? count.error() : element.error());
            }
            auto layout = ValueLayout(document, *element);
            if (!layout || !*layout || (*layout)->alignment != kRegisterBytes || *count > kMaxDrawConstantsBytes / (*layout)->size) {
                return layout ? Optional<FieldLayout>() : std::move(layout);
            }
            (*layout)->size *= *count;
            return layout;
        }

        /// The components of a `float` .. `float4` field, 0 for every other type
        std::expected<uint32_t, String> FloatComponents(const Document& document, JsonView type) {
            constexpr StringView kWhat = "the type of a draw block field";
            const bool isVector = Document::KindIs(type, kVector);
            if (!isVector && !Document::KindIs(type, kScalar)) {
                return 0u;
            }
            const auto element = isVector ? document.Need(type, kElementType, kWhat) : std::expected<JsonView, String>(type);
            if (!element) {
                return std::unexpected(element.error());
            }
            const auto scalar = document.Need(*element, kScalarType, kWhat);
            if (!scalar) {
                return std::unexpected(scalar.error());
            }
            if (!scalar->TextEquals(kFloat32)) {
                return 0u;
            }
            return isVector ? document.NeedU32(type, kElementCount, kWhat) : std::expected<uint32_t, String>(1u);
        }

        /// The name of @p object, which a material file has to be able to write
        std::expected<String, String> MemberName(const Document& document, JsonView object, StringView what) {
            const auto name = document.Need(object, kName, what);
            if (!name) {
                return std::unexpected(name.error());
            }
            String text;
            name->ReadText(text);
            if (text.empty() || text.size() > kMaxShaderMemberNameBytes) {
                return document.Refuse(Format("the name of {} is empty or longer than {} bytes", what, kMaxShaderMemberNameBytes));
            }
            return text;
        }

        /// The parameters of the draw block: its float fields, at offsets every form agrees on
        std::expected<void, String> ReadParameters(const Document& document, JsonView layout, ShaderReflection& reflection) {
            const auto type = document.Need(layout, kType, "the push constant block");
            if (!type) {
                return std::unexpected(type.error());
            }
            if (!Document::KindIs(*type, kStruct)) {
                return {};
            }
            const auto fields = document.NeedArray(*type, kFields, "the push constant block");
            if (!fields) {
                return std::unexpected(fields.error());
            }
            uint32_t end = 0;
            bool shared = true;  // whether every form still puts the next field at the same byte
            for (const JsonView field : fields->Items()) {
                const auto binding = document.Need(field, kBinding, "a draw block field");
                if (!binding) {
                    return std::unexpected(binding.error());
                }
                if (!Document::KindIs(*binding, kUniform)) {
                    continue;
                }
                const auto fieldType = document.Need(field, kType, "a draw block field");
                const auto offset = document.NeedU32(*binding, kOffset, "a draw block field");
                if (!fieldType || !offset) {
                    return std::unexpected(fieldType ? offset.error() : fieldType.error());
                }
                const auto taken = SharedLayout(document, *fieldType);
                const auto components = FloatComponents(document, *fieldType);
                if (!taken || !components) {
                    return std::unexpected(taken ? components.error() : taken.error());
                }
                shared = shared && *taken && *offset == AlignUp(end, (*taken)->alignment);
                if (*components != 0) {
                    const auto name = MemberName(document, field, "a draw block field");
                    if (!name) {
                        return std::unexpected(name.error());
                    }
                    if (!shared) {
                        return document.Refuse(Format(
                            "the draw block field '{}' is not at the same byte in every shader form: a float3 takes 16 bytes in Metal, and arrays and structs differ too, so give each float3 16 bytes "
                            "of its own and put the floats before such fields",
                            *name));
                    }
                    if (*offset > reflection.drawConstantsSize || *components * kWordBytes > reflection.drawConstantsSize - *offset) {
                        return document.Refuse(Format("the draw block field '{}' reaches past the block", *name));
                    }
                    reflection.parameters.push_back(ShaderParameter{.name = *name, .offset = *offset, .components = *components});
                }
                if (shared) {
                    end = *offset + (*taken)->size;
                }
            }
            return {};
        }

        /// The constant buffers of the shader: the frame block at set 0 binding 0 and the push constant block, either of which may be absent
        std::expected<void, String> ReadConstantBuffers(const Document& document, ShaderReflection& reflection) {
            for (const JsonView parameter : document.Parameters().Items()) {
                const Optional<JsonView> binding = parameter.IsObject() ? parameter.Find(kBinding) : std::nullopt;
                const Optional<JsonView> type = parameter.IsObject() ? parameter.Find(kType) : std::nullopt;
                if (!binding || !type || !Document::KindIs(*type, kConstantBuffer)) {
                    continue;
                }
                const auto space = document.MaybeU32(*binding, kSpace, "a parameter's binding", 0);
                const auto index = document.MaybeU32(*binding, kIndex, "a parameter's binding", 0);
                if (!space || !index) {
                    return std::unexpected(space ? index.error() : space.error());
                }
                const bool isDraw = Document::KindIs(*binding, kPushConstantBuffer);
                if (!isDraw && !(Document::KindIs(*binding, kDescriptorTableSlot) && *space == 0 && *index == 0)) {
                    continue;
                }
                const StringView what = isDraw ? StringView("the push constant block") : StringView("the frame block");
                const auto layout = ElementLayout(document, parameter, what);
                if (!layout) {
                    return std::unexpected(layout.error());
                }
                const auto size = ConstantBufferSize(document, *layout, what);
                if (!size) {
                    return std::unexpected(size.error());
                }
                if (!isDraw) {
                    reflection.frameConstantsSize = *size;
                    continue;
                }
                if (*size > kMaxDrawConstantsBytes) {
                    return document.Refuse(Format("the draw block takes {} bytes, over the {} a draw may have", *size, kMaxDrawConstantsBytes));
                }
                reflection.drawConstantsSize = AlignUp(*size, kConstantsAlignment);
                if (auto read = ReadParameters(document, *layout, reflection); !read) {
                    return read;
                }
            }
            return {};
        }

        /// The locations a vertex input of @p type and @p binding takes: a struct is walked field by field, any other value takes its own
        std::expected<void, String> AddInputLocations(const Document& document, JsonView type, JsonView binding, uint32_t depth, Vector<uint32_t>& locations) {
            if (!Document::KindIs(binding, kVaryingInput)) {
                return {};
            }
            if (Document::KindIs(type, kStruct)) {
                if (depth >= kMaxInputNesting) {
                    return document.Refuse(String("a vertex input nests structs too deep"));
                }
                const auto fields = document.NeedArray(type, kFields, "a vertex input struct");
                if (!fields) {
                    return std::unexpected(fields.error());
                }
                for (const JsonView field : fields->Items()) {
                    const Optional<JsonView> fieldBinding = field.IsObject() ? field.Find(kBinding) : std::nullopt;
                    const auto fieldType = document.Need(field, kType, "a vertex input field");
                    if (!fieldType) {
                        return std::unexpected(fieldType.error());
                    }
                    if (fieldBinding) {
                        if (auto added = AddInputLocations(document, *fieldType, *fieldBinding, depth + 1, locations); !added) {
                            return added;
                        }
                    }
                }
                return {};
            }
            const auto first = document.NeedU32(binding, kIndex, "a vertex input");
            const auto count = document.MaybeU32(binding, kCount, "a vertex input", 1);
            if (!first || !count) {
                return std::unexpected(first ? count.error() : first.error());
            }
            for (uint32_t offset = 0; offset < *count; ++offset) {
                locations.push_back(*first + offset);
            }
            return {};
        }

        std::expected<void, String> ReadVertexInputs(const Document& document, ShaderReflection& reflection) {
            const Optional<JsonView> inputs = document.Entry().Find(kParameters);
            if (!inputs || !inputs->IsArray()) {
                return {};
            }
            for (const JsonView input : inputs->Items()) {
                const Optional<JsonView> binding = input.IsObject() ? input.Find(kBinding) : std::nullopt;
                const auto type = document.Need(input, kType, "a parameter of the vertex entry");
                if (!type) {
                    return std::unexpected(type.error());
                }
                if (binding) {
                    if (auto added = AddInputLocations(document, *type, *binding, 0, reflection.vertexLocations); !added) {
                        return added;
                    }
                }
            }
            return {};
        }

        /// What the entry point uses of the global parameters: the parameters its `bindings` name with `used` set
        std::expected<Vector<JsonView>, String> UsedParameters(const Document& document) {
            Vector<JsonView> used;
            const Optional<JsonView> bindings = document.Entry().Find(kBindings);
            if (!bindings || !bindings->IsArray()) {
                return used;
            }
            for (const JsonView entryBinding : bindings->Items()) {
                const auto name = document.Need(entryBinding, kName, "a binding of the entry point");
                if (!name) {
                    return std::unexpected(name.error());
                }
                const Optional<JsonView> binding = entryBinding.Find(kBinding);
                if (!binding || !IsUsed(*binding)) {
                    continue;
                }
                String text;
                name->ReadText(text);
                const Optional<JsonView> parameter = FindParameter(document.Parameters(), text);
                if (!parameter) {
                    return document.Refuse(Format("the entry point binds '{}', which is no parameter", text));
                }
                used.push_back(*parameter);
            }
            return used;
        }

        /// The element stride of the structured buffer the vertex entry reads: the size of its element rounded up to its alignment
        std::expected<void, String> ReadStorageStride(const Document& document, const Vector<JsonView>& used, ShaderReflection& reflection) {
            for (const JsonView parameter : used) {
                const Optional<JsonView> type = parameter.Find(kType);
                const Optional<JsonView> shape = type ? type->Find(kBaseShape) : std::nullopt;
                if (!type || !Document::KindIs(*type, kResource) || !shape || !shape->TextEquals(kStructuredBuffer)) {
                    continue;
                }
                if (reflection.storageStride != 0) {
                    return document.Refuse(String("the vertex entry reads more than one structured buffer"));
                }
                const auto element = document.Need(*type, "resultType", "a structured buffer");
                if (!element) {
                    return std::unexpected(element.error());
                }
                const auto sizes = document.NeedArray(*element, "sizes", "the element of a structured buffer");
                if (!sizes) {
                    return std::unexpected(sizes.error());
                }
                for (const JsonView size : sizes->Items()) {
                    if (!Document::KindIs(size, kUniform)) {
                        continue;
                    }
                    const auto value = document.NeedU32(size, "value", "the size of a structured buffer's element");
                    const auto alignment = document.MaybeU32(size, "alignment", "the size of a structured buffer's element", 1);
                    if (!value || !alignment) {
                        return std::unexpected(value ? alignment.error() : value.error());
                    }
                    const uint32_t step = std::max(*alignment, 1u);
                    reflection.storageStride = AlignUp(*value, step);
                }
                if (reflection.storageStride == 0) {
                    return document.Refuse(String("a structured buffer's element has no uniform size"));
                }
            }
            return {};
        }

        /// The textures the fragment entry reads
        struct FragmentTextures {
            Vector<String> names;  ///< one per slot from 0 without a gap
            bool screen = false;   ///< the last is the screen texture
        };

        std::expected<FragmentTextures, String> ReadTextures(const Document& document, const Vector<JsonView>& used) {
            Array<String, kMaxNumberedTextureSlots> names;
            uint32_t count = 0;
            String screenName;
            for (const JsonView parameter : used) {
                const Optional<JsonView> type = parameter.Find(kType);
                const Optional<JsonView> shape = type ? type->Find(kBaseShape) : std::nullopt;
                if (!type || !Document::KindIs(*type, kResource) || !shape || shape->TextEquals(kStructuredBuffer)) {
                    continue;
                }
                const auto parameterName = MemberName(document, parameter, "a texture parameter");
                if (!parameterName) {
                    return std::unexpected(parameterName.error());
                }
                if (!shape->TextEquals(kTexture2D)) {
                    if (shape->Text() && shape->Text()->starts_with(kTexturePrefix)) {
                        return document.Refuse(Format("the texture '{}' is not a texture2D", *parameterName));
                    }
                    continue;
                }
                const auto binding = document.Need(parameter, kBinding, "a texture parameter");
                if (!binding) {
                    return std::unexpected(binding.error());
                }
                const auto space = document.MaybeU32(*binding, kSpace, "a texture's binding", 0);
                const auto index = document.MaybeU32(*binding, kIndex, "a texture's binding", 0);
                if (!space || !index) {
                    return std::unexpected(space ? index.error() : space.error());
                }
                if (Document::KindIs(*binding, kDescriptorTableSlot) && *space == 0 && *index == kScreenTextureIndex) {
                    if (!screenName.empty() && screenName != *parameterName) {
                        return document.Refuse(Format("the textures '{}' and '{}' are both declared with BAGI_SCREEN_TEXTURE, and a shader has one screen texture", screenName, *parameterName));
                    }
                    screenName = *parameterName;
                    continue;
                }
                if (!Document::KindIs(*binding, kDescriptorTableSlot) || *index != 0 || *space < kFirstTextureSpace) {
                    return document.Refuse(Format("the texture '{}' is not declared with BAGI_TEXTURE(slot)", *parameterName));
                }
                const uint32_t slot = *space - static_cast<uint32_t>(kFirstTextureSpace);
                if (slot >= kMaxNumberedTextureSlots) {
                    return document.Refuse(Format("the texture '{}' is in slot {}, and the engine has {} slots for BAGI_TEXTURE", *parameterName, slot, kMaxNumberedTextureSlots));
                }
                if (names[slot].empty()) {
                    names[slot] = *parameterName;
                    ++count;
                }
            }
            for (uint32_t slot = 0; slot < count; ++slot) {
                if (names[slot].empty()) {
                    return document.Refuse(Format("the texture slots of the fragment entry have a gap at slot {}", slot));
                }
            }
            FragmentTextures textures{.names = Vector<String>(names.begin(), names.begin() + count)};
            if (!screenName.empty()) {
                textures.names.push_back(std::move(screenName));
                textures.screen = true;
            }
            return textures;
        }

        constexpr StringView kVertexLabel = "reflection of the vertex entry";
        constexpr StringView kFragmentLabel = "reflection of the fragment entry";
        constexpr StringView kVertexStage = "vertex";
        constexpr StringView kFragmentStage = "fragment";

    }  // namespace

    std::expected<void, String> ApplyShaderParameters(Span<const ShaderParameterDescriptor> declared, ShaderReflection& reflection) {
        for (const ShaderParameterDescriptor& value : declared) {
            const auto found = std::ranges::find(reflection.parameters, value.name, &ShaderParameter::name);
            if (found == reflection.parameters.end()) {
                return std::unexpected(Format("parameter '{}' of the descriptor is no float field of the draw block", value.name));
            }
            if (value.color && found->components < kMinColorComponents) {
                return std::unexpected(Format("parameter '{}' is marked as a colour and has {} components, not 3 or 4", value.name, found->components));
            }
            found->defaultValue = {value.x, value.y, value.z, value.w};
            found->color = value.color;
        }
        return {};
    }

    std::expected<ShaderReflection, String> ParseShaderReflection(StringView vertexJson, Optional<StringView> fragmentJson) {
        ShaderReflection reflection;
        reflection.fragmentStage = fragmentJson.has_value();

        Document vertex(kVertexLabel);
        if (auto opened = vertex.Open(vertexJson, kVertexStage); !opened) {
            return std::unexpected(std::move(opened.error()));
        }
        if (auto read = ReadConstantBuffers(vertex, reflection); !read) {
            return std::unexpected(std::move(read.error()));
        }
        if (auto read = ReadVertexInputs(vertex, reflection); !read) {
            return std::unexpected(std::move(read.error()));
        }
        const auto vertexUsed = UsedParameters(vertex);
        if (!vertexUsed) {
            return std::unexpected(vertexUsed.error());
        }
        if (auto read = ReadStorageStride(vertex, *vertexUsed, reflection); !read) {
            return std::unexpected(std::move(read.error()));
        }

        if (fragmentJson) {
            Document fragment(kFragmentLabel);
            if (auto opened = fragment.Open(*fragmentJson, kFragmentStage); !opened) {
                return std::unexpected(std::move(opened.error()));
            }
            const auto fragmentUsed = UsedParameters(fragment);
            if (!fragmentUsed) {
                return std::unexpected(fragmentUsed.error());
            }
            auto textures = ReadTextures(fragment, *fragmentUsed);
            if (!textures) {
                return std::unexpected(std::move(textures.error()));
            }
            reflection.textureNames = std::move(textures->names);
            reflection.screenTexture = textures->screen;
            reflection.textureSlots = static_cast<uint32_t>(reflection.textureNames.size());
        }
        return reflection;
    }

    std::expected<ShaderReflection, String> ReflectShader(const ShaderCompileRequest& request) {
        if (auto checked = ShaderToolRun::CheckRequest(request, false); !checked) {
            return std::unexpected(std::move(checked.error()));
        }
        const String sourceName(Path(StringView(request.sourcePath)).Filename().View());
        ShaderToolRun::WorkFiles files(request.workFolder);

        auto reflect = [&](ShaderStage stage, const String& entry) -> std::expected<String, String> {
            const StringView stageName = EnumUtils<ShaderStage>::ToString(stage);
            const String jsonPath = files.Name(Format("Reflection.{}.json", stageName));
            const String spirvPath = files.Name(Format("Reflection.{}.spv", stageName));
            const auto ran = ShaderToolRun::Run(ShaderToolRun::SlangArguments(request, ShaderForm::VulkanSpirv, stage, entry, spirvPath, jsonPath), request.toolDidNotRun);
            if (!ran) {
                return std::unexpected(Format("{} {} stage of {}: {}", EnumUtils<ShaderForm>::ToString(ShaderForm::VulkanSpirv), stageName, sourceName, ran.error()));
            }
            const auto bytes = ReadFileBytes(jsonPath);
            if (!bytes) {
                return std::unexpected(Format("{} stage of {}: the tool wrote no reflection: {}", stageName, sourceName, bytes.error()));
            }
            return String(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        };

        const auto vertexJson = reflect(ShaderStage::Vertex, request.descriptor.vertexEntry);
        if (!vertexJson) {
            return std::unexpected(vertexJson.error());
        }
        Optional<String> fragmentJson;
        if (request.descriptor.HasFragmentStage()) {
            auto json = reflect(ShaderStage::Fragment, request.descriptor.fragmentEntry);
            if (!json) {
                return std::unexpected(std::move(json.error()));
            }
            fragmentJson = std::move(*json);
        }
        auto reflection = ParseShaderReflection(*vertexJson, fragmentJson ? Optional<StringView>(StringView(*fragmentJson)) : std::nullopt);
        if (!reflection) {
            return std::unexpected(Format("{}: {}", sourceName, reflection.error()));
        }
        if (auto applied = ApplyShaderParameters({request.descriptor.parameters.data(), request.descriptor.parameters.size()}, *reflection); !applied) {
            return std::unexpected(Format("{}: {}", sourceName, applied.error()));
        }
        return reflection;
    }

}  // namespace BECore
