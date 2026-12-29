#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        struct KnownEmitter {
            StringView file;
            size_t calls;
            StringView reason;  ///< why no unsaved work is lost there
        };

        constexpr KnownEmitter kKnownEmitters[] = {
            {"src/Application/Application.cpp", 2, "a finished replay and the idle exit: a program's own end, which must not wait for a person"},
            {"src/Modules/BECore/Control/ControlBuiltins.cpp", 1, "the control method that quits: a question would leave its client waiting"},
            {"src/Modules/BECore/Lifecycle/AppLifecycle.cpp", 2, "RequestQuit once no guard holds it, and a Back that nobody takes"},
            {"src/Widgets/EditorLayout/AppUpdate/AppUpdater.cpp", 1, "the restart into a new build, refused over unsaved documents and typed text"},
            {"src/Widgets/EditorLayout/EditorLayoutWidget.cpp", 2, "behind the leave question, and after the discard of a phone's edits that the person confirmed"},
            {"src/Widgets/Projects/NewAppPanelModel.cpp", 1, "an agent opens a project in place of this editor, and editor_command refuses that over unsaved edits"},
            {"tools/stress/src/Stress/Components/StressRunComponent.cpp", 1, "the end of a stress run"},
        };

        constexpr StringView kCalls[] = {"QuitEvent::Emit", "EndEditorRequestEvent::Emit"};
        constexpr StringView kSourceRoots[] = {"src", "tools/stress", "tools/demo", "tools/player"};
        constexpr StringView kExtensions[] = {".cpp", ".h", ".hpp", ".inl", ".m", ".mm"};
        /// The vendored folders, and the tests, which emit what they test
        constexpr StringView kSkippedFolders[] = {"Modules/EABase/", "Modules/JoltPhysics/", "Modules/Luau/",    "Modules/RmlUi/", "Modules/basisu/", "Modules/box2d/", "Modules/dr_libs/",
                                                  "Modules/fmt/",    "Modules/imgui/",       "Modules/pugixml/", "Modules/stb/",   "Modules/tracy/",  "tests/"};

        bool IsScanned(StringView relativePath) {
            const bool skipped = eastl::any_of(eastl::begin(kSkippedFolders), eastl::end(kSkippedFolders), [relativePath](StringView folder) { return relativePath.starts_with(folder); });
            return !skipped && eastl::any_of(eastl::begin(kExtensions), eastl::end(kExtensions), [relativePath](StringView extension) { return relativePath.ends_with(extension); });
        }

        /// The calls of @p text that end the program, a comment's mention not counted
        size_t CountCalls(StringView text) {
            size_t calls = 0;
            TextReader lines(text);
            while (const Optional<StringView> line = lines.ReadLine()) {
                const size_t start = line->find_first_not_of(" \t");
                if (start == StringView::npos || (*line)[start] == '*') {
                    continue;
                }
                const size_t comment = line->find("//");
                for (const StringView call : kCalls) {
                    for (size_t at = line->find(call); at < comment; at = line->find(call, at + call.size())) {
                        ++calls;
                    }
                }
            }
            return calls;
        }

    }  // namespace

    // A new way for the program to end by itself would pass every guard of the editor's unsaved work
    TEST(ProgramEndEmittersTest, EveryCallThatEndsTheProgramIsKnown) {
        const Path repository = Path(__FILE__).Parent().Parent().Parent();
        Map<String, size_t> found;
        for (const StringView sourceRoot : kSourceRoots) {
            const Path folder = repository / sourceRoot;
            size_t read = 0;
            const auto walked = WalkDirectory(folder.View(), WalkMode::Tree, [&](StringView relativePath, FileKind kind) {
                if (kind == FileKind::File && IsScanned(relativePath)) {
                    ++read;
                    if (const size_t calls = CountCalls(ReadFile(folder / relativePath)); calls != 0) {
                        found[Format("{}/{}", sourceRoot, relativePath)] = calls;
                    }
                }
                return true;
            });
            ASSERT_TRUE(walked.has_value()) << walked.error().c_str();
            ASSERT_GT(read, 0u) << "no source was read under " << String(sourceRoot).c_str();
        }

        for (const KnownEmitter& known : kKnownEmitters) {
            const String file(known.file.data(), known.file.size());
            const auto row = found.find(file);
            const size_t calls = row == found.end() ? 0 : row->second;
            EXPECT_EQ(calls, known.calls) << file.c_str() << ": known for " << String(known.reason).c_str()
                                          << ". One call more goes through AppLifecycle::RequestQuit or the editor's leave question, or the row says why not; one less lowers the row";
            if (row != found.end()) {
                found.erase(row);
            }
        }
        for (const auto& [file, calls] : found) {
            ADD_FAILURE() << file.c_str() << " ends the program (" << calls
                          << " calls) and is not listed: go through AppLifecycle::RequestQuit or the editor's leave question, or add a row to kKnownEmitters with the reason";
        }
    }

}  // namespace BECore::Tests
