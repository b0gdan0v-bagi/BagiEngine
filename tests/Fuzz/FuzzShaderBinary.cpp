#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    void FuzzShaderBinary(const uint8_t* data, size_t size) {
        const std::expected<CompiledShader, String> shader = ReadShaderBinary({data, size});
        if (!shader) {
            FUZZ_CHECK(IsTidyMessage(shader.error()));
            return;
        }

        // The format has one set of bytes per shader, so what was accepted is the file the writer makes, and every shorter file is refused
        const Vector<uint8_t> written = WriteShaderBinary(*shader);
        FUZZ_CHECK(written.size() == size && std::equal(written.begin(), written.end(), data));
        FUZZ_CHECK(WriteShaderBinary(*shader) == written);
        const std::expected<CompiledShader, String> again = ReadShaderBinary({written.data(), written.size()});
        FUZZ_CHECK(again && *again == *shader);

        // A copy of its own, so a read past the end is the sanitizer's finding
        const Vector<uint8_t> cut(data, data + size - 1);
        FUZZ_CHECK(!ReadShaderBinary({cut.data(), cut.size()}));
    }

}  // namespace BECore::Fuzz
