// The texture cook as a program of its own, for a checkout (src/Modules/TextureCook/CLAUDE.md)

#include <TextureCook/TextureFolderCook.h>
#include <cstdio>

namespace {

    void Write(std::FILE* stream, BECore::StringView text) {
        std::fwrite(text.data(), 1, text.size(), stream);  //-NoStd: the report is the program's output, no logger runs
    }

}  // namespace

int main(int argc, char* argv[]) {
    using namespace BECore;

    const Vector<String> arguments(argv + 1, argv + argc);
    return RunTextureCook({arguments.data(), arguments.size()}, [](StringView line, bool isError) {
        std::FILE* stream = isError ? stderr : stdout;
        Write(stream, line);
        Write(stream, "\n");
        // A cook of many pictures is slow enough to watch
        std::fflush(stream);
    });
}
