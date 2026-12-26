#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>
#include <random>

namespace BECore::Tests {

    /**
     * A name in the system temp folder that only this process uses: "<stem>_<tag>", the tag drawn once per process.
     * ctest -j runs the tests of one executable in parallel processes, and two checkouts (the parallel todo-loop
     * workers) may run the same tests at the same moment, so a fixed name, or one made of the test name alone, can be
     * cleared or overwritten by another process. The caller removes what it made (a crashed run leaves its folder).
     */
    inline Path TestTempPath(const String& stem) {
        static const String tag = Format("{:08x}", std::random_device{}());
        const String name = Format("{}_{}", stem, tag);
        return SystemTempDirectory() / name;
    }

    /// TestTempPath("<prefix>_<name of the running test>"): one folder per test and per process
    inline Path TestTempDirectory(const String& prefix) {
        return TestTempPath(Format("{}_{}", prefix, ::testing::UnitTest::GetInstance()->current_test_info()->name()));
    }

    /// The folder TestTempDirectory(prefix), cleared and created by the constructor and removed with the object
    class TestTempFolder {
    public:
        explicit TestTempFolder(const String& prefix) : _path(TestTempDirectory(prefix)) {
            MakeEmptyDirectory(_path);
        }
        ~TestTempFolder() {
            RemoveDirectory(_path);
        }
        TestTempFolder(const TestTempFolder&) = delete;
        TestTempFolder& operator=(const TestTempFolder&) = delete;

        /// The folder itself, absolute
        [[nodiscard]] const Path& Root() const {
            return _path;
        }

        /// The absolute path of @p name in the folder; nothing is written
        String PathOf(const char* name) const {
            return String((_path / name).View());
        }

        /// Writes a file and returns its absolute path, which the file system takes as it is
        String Write(const char* name, const String& content) const {
            WriteFile(_path / name, content);
            return PathOf(name);
        }

    private:
        Path _path;
    };

}  // namespace BECore::Tests
