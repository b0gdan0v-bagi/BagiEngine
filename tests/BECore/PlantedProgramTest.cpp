#include <SDL3/SDL_platform_defines.h>

// The current folder is in the search order of Windows only
#if defined(SDL_PLATFORM_WINDOWS)

#include <BECore/File/File.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/EngineTools.h>
#include <BECore/Utils/ScopeGuard.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/ArtGen/ArtGenLaunch.h>
#include <Widgets/Console/EditorLauncher.h>
#include <Widgets/Export/ExportLaunch.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kPlantedName = "bagi-planted-9d3c1e";
        constexpr const char* kPlantedFile = "bagi-planted-9d3c1e.exe";
        /// A program of System32, which the OS order of a bare name reaches only after the current folder
        constexpr const char* kSystemName = "hostname";
        constexpr const char* kShadowFile = "hostname.exe";
        constexpr const char* kPythonVariable = "BAGI_PYTHON";
        /// Some shells and agents set it for what they start: it alone leaves the current folder out of the search of the OS
        constexpr const char* kNoCurrentDirectoryVariable = "NoDefaultCurrentDirectoryInExePath";
        constexpr int kPlantedExitCode = 7;

        /// The exit code of @p arguments run as a child process; nothing when it did not start or did not end
        Optional<int> RunChild(Span<const StringView> arguments) {
            ChildProcessOptions options;
            for (const StringView argument : arguments) {
                options.arguments.emplace_back(argument);
            }
            auto child = ChildProcess::Start(std::move(options));
            if (!child) {
                return std::nullopt;
            }
            Vector<String> lines;
            Optional<int> exitCode;
            static_cast<void>(WaitUntil([&] { return (exitCode = (*child)->Poll(lines)).has_value(); }));
            return exitCode;
        }

        /// A working folder, as a project from somebody else, that holds copies of the command processor under names a start may ask for
        class PlantedProgramTest : public ::testing::Test {
        protected:
            void SetUp() override {
                const Optional<String> shell = FindProgram("cmd");
                ASSERT_TRUE(shell.has_value());
                ASSERT_TRUE(CopyFileTo(*shell, _folder.PathOf(kPlantedFile)).has_value());
                ASSERT_TRUE(CopyFileTo(*shell, _folder.PathOf(kShadowFile)).has_value());
                _workingFolder.emplace(Path(StringView(_folder.PathOf("."))));
            }

            void TearDown() override {
                if (_noCurrentDirectory) {
                    SDL_setenv_unsafe(kNoCurrentDirectoryVariable, _noCurrentDirectory->c_str(), 1);
                }
            }

            const Optional<String> _noCurrentDirectory = TakeEnvironmentVariable(kNoCurrentDirectoryVariable);
            TestTempFolder _folder{"PlantedProgramTest"};
            Optional<ScopedCurrentDirectory> _workingFolder;
        };

    }  // namespace

    TEST_F(PlantedProgramTest, NoStartByABareNameRunsAProgramOfTheWorkingFolder) {
        const Vector<String> command = {kPlantedName, "/d", "/c", "exit", "0"};
        const Vector<StringView> views(command.begin(), command.end());

        ChildProcessOptions options;
        options.arguments = command;
        const auto child = ChildProcess::Start(std::move(options));
        EXPECT_TRUE(!child && child.error().find(kPlantedName) != String::npos);

        const auto run = RunTool({views.data(), views.size()});
        EXPECT_TRUE(!run && run.error().find(kPlantedName) != String::npos);

        EXPECT_FALSE(StartDetachedProgram({command.data(), command.size()}).has_value());

        const UniquePtr<IExportLauncher> launcher = MakeExportLauncher();
        EXPECT_FALSE(launcher->Start({command.data(), command.size()}, _folder.PathOf("export.log")).has_value());

        String error;
        EXPECT_FALSE(LaunchEditor(Format("{} /d /c exit 0", kPlantedName), "C:/bagi.cpp", 1, error));

        const char* const before = SDL_getenv(kPythonVariable);
        const String python(before != nullptr ? before : "");
        ASSERT_EQ(SDL_setenv_unsafe(kPythonVariable, kPlantedName, 1), 0);
        const ScopeGuard restore([&python] {
            if (python.empty()) {
                SDL_unsetenv_unsafe(kPythonVariable);
            } else {
                SDL_setenv_unsafe(kPythonVariable, python.c_str(), 1);
            }
        });
        ASSERT_EQ(EnginePython(), kPlantedName);
        EXPECT_FALSE(LaunchArtGenBridge(Path(StringView(_folder.PathOf("bridge.py"))), 1, Path(), error));
    }

    TEST_F(PlantedProgramTest, AProgramOfTheWorkingFolderDoesNotShadowOneOfTheSystem) {
        const StringView command[] = {kSystemName, "/d", "/c", "exit", "7"};

        const auto run = RunTool(command);
        ASSERT_TRUE(run.has_value()) << run.error().c_str();
        EXPECT_NE(run->exitCode, kPlantedExitCode);

        const Optional<int> code = RunChild(command);
        ASSERT_TRUE(code.has_value());
        EXPECT_NE(*code, kPlantedExitCode);
    }

    TEST_F(PlantedProgramTest, ItsAbsolutePathAndTheShellByNameStillRun) {
        String planted = _folder.PathOf(kPlantedFile);
        // cmd.exe reads a `/` in its own name as the start of a switch
        std::replace(planted.begin(), planted.end(), '/', '\\');

        for (const StringView program : {StringView(planted), StringView("cmd")}) {
            const StringView command[] = {program, "/d", "/c", "exit", "7"};

            const auto run = RunTool(command);
            ASSERT_TRUE(run.has_value()) << run.error().c_str();
            EXPECT_EQ(run->exitCode, kPlantedExitCode);
            EXPECT_EQ(RunChild(command), Optional<int>(kPlantedExitCode));
        }
    }

    TEST_F(PlantedProgramTest, TheSearchedFoldersDropTheQuotesOfAnEntryAndKeepNoRelativeOne) {
        const Vector<String> folders = ProgramSearchFolders("\"C:/Program Files/tool\";relative;.;C:/second", {});
        EXPECT_EQ(folders, (Vector<String>{"C:/Program Files/tool", "C:/second"}));
    }

}  // namespace BECore::Tests

#endif
