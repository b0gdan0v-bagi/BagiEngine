#include <BECore/File/File.h>
#include <BECore/Format/Format.h>
#include <Common/EngineEnvironment.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <RmlUiHost/RmlUiFileInterface.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// `inside/` is mounted as content, `outside/` beside it is nobody's
        class RmlUiFileConfinedTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeDirectory(_folder.Root() / "inside");
                MakeDirectory(_folder.Root() / "outside");
                WriteFile(_folder.Root() / "inside" / "screen.rml", "<rml/>");
                WriteFile(_folder.Root() / "outside" / "screen.rml", "<rml/>");
                _mount.emplace(_folder.Root() / "inside");
                _files.BeginRecording();
            }

            /// Whether the interface opened @p path; the handle is closed again
            bool Opens(StringView path) {
                const Rml::FileHandle handle = _files.Open(Rml::String(path.data(), path.size()));
                if (handle != 0) {
                    _files.Close(handle);
                }
                return handle != 0;
            }

            /// A file that is not opened is not watched for a change either: the watch would ask the disk about it
            void ExpectRefused(StringView path) {
                EXPECT_FALSE(Opens(path)) << String(path).c_str();
                EXPECT_TRUE(_files.EndRecording().empty()) << String(path).c_str();
                _files.BeginRecording();
            }

            [[nodiscard]] String OutsideFile() const {
                return String((_folder.Root() / "outside" / "screen.rml").View());
            }

            TestTempFolder _folder{"RmlUiFileConfined"};
            Optional<ScopedContentMount> _mount;
            RmlUiFileInterface _files;
        };

    }  // namespace

    TEST_F(RmlUiFileConfinedTest, AnAbsolutePathOutsideTheContentIsNotOpened) {
        ExpectRefused(OutsideFile());
    }

#ifdef _WIN32
    /// The device form names a file of this machine, so it shows what a network path would get without asking any host
    TEST_F(RmlUiFileConfinedTest, ADevicePathOutsideTheContentIsNotOpened) {
        ExpectRefused(Format("//?/{}", OutsideFile()));
    }
#endif

    /// The `.invalid` domain resolves to no host
    TEST_F(RmlUiFileConfinedTest, ANetworkPathIsNotOpened) {
        ExpectRefused("//host.invalid/share/screen.rml");
        ExpectRefused(R"(\\host.invalid\share\screen.rml)");
    }

    TEST_F(RmlUiFileConfinedTest, AFileOfTheContentOpensByItsAbsoluteAndItsVirtualPath) {
        EXPECT_TRUE(Opens((_folder.Root() / "inside" / "screen.rml").View()));
        EXPECT_TRUE(Opens(_mount->VirtualPath("screen.rml")));
    }

    /// Hot reload notices a file that was not there at the load, so it has to be watched without being opened
    TEST_F(RmlUiFileConfinedTest, AFileThatTheContentDoesNotHaveYetIsWatched) {
        EXPECT_FALSE(Opens((_folder.Root() / "inside" / "later.rml").View()));

        EXPECT_EQ(_files.EndRecording().size(), 1u);
    }

    TEST_F(RmlUiFileConfinedTest, ARelativeFileOfTheWorkingFolderOpens) {
        const ScopedCurrentDirectory enter(_folder.Root() / "outside");

        EXPECT_TRUE(Opens("screen.rml"));
    }

}  // namespace BECore::Tests
