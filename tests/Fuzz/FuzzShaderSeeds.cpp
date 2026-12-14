#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <Fuzz/FuzzSeeds.h>

namespace BECore::Fuzz {

    namespace {

        constexpr const char* kShaderBinaryFolder = "shader_binary";

        Vector<uint8_t> Code(StringView text) {
            return Vector<uint8_t>(text.begin(), text.end());
        }

        /// A coloured, textured shader in two forms; the SPIR-V words and the source texts are stand-ins for what the tools write, since the reader
        /// looks at the container and not at the code
        CompiledShader MakeTexturedShader() {
            CompiledShader shader;
            shader.name = "Textured";
            shader.reflection.frameConstantsSize = 80;
            shader.reflection.textureSlots = 1;
            shader.reflection.vertexLocations = {0, 1, 2};
            shader.reflection.textureNames = {"baseColor"};
            shader.reflection.drawConstantsSize = 32;
            shader.reflection.parameters = {{.name = "tint", .offset = 0, .components = 4, .defaultValue = {1.0f, 0.5f, 0.25f, 1.0f}, .color = true},
                                            {.name = "gloss", .offset = 16, .components = 1, .defaultValue = {0.5f}}};
            shader.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Vertex, {0x03, 0x02, 0x23, 0x07, 0x00, 0x03, 0x01, 0x00});
            shader.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Fragment, {0x03, 0x02, 0x23, 0x07, 0x00, 0x03, 0x01, 0x00, 0x01});
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, Code("#version 300 es\nvoid main() {}\n"));
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, Code("#version 300 es\nvoid main() {}\n"));
            return shader;
        }

        /// A depth-only shader of one form, with a storage buffer and a draw block
        CompiledShader MakeDepthShader() {
            CompiledShader shader;
            shader.name = "Depth";
            shader.reflection.frameConstantsSize = 64;
            shader.reflection.drawConstantsSize = 80;
            shader.reflection.fragmentStage = false;
            shader.reflection.storageStride = 16;
            shader.reflection.vertexLocations = {0, 3, 4, 5, 6};
            shader.blobs.Set(ShaderForm::Metal, ShaderStage::Vertex, Code("vertex float4 vsMain() { return 0; }\n"));
            return shader;
        }

        FuzzBytes SeedBytes(const CompiledShader& shader) {
            const Vector<uint8_t> bytes = WriteShaderBinary(shader);
            return FuzzBytes(bytes.begin(), bytes.end());
        }

    }  // namespace

    void AddShaderSeeds(Vector<FuzzSeedFile>& seeds) {
        seeds.push_back({kShaderBinaryFolder, "textured.bin", SeedBytes(MakeTexturedShader())});
        seeds.push_back({kShaderBinaryFolder, "depth-only.bin", SeedBytes(MakeDepthShader())});
    }

}  // namespace BECore::Fuzz
