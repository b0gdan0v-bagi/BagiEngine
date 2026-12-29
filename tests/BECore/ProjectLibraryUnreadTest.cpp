// `projects.json` that cannot be read now or is broken: its rows are never written over.

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Common/EngineEnvironment.h>
#include <Common/LockedFile.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Projects/ProjectLibrary.h>
#include <Widgets/Projects/ProjectsPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    class ProjectLibraryUnreadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            ProjectsPanelModel::ResetStartForTests();
            CoreManager::GetFrameDemand().Reset();
        }

        static Path MakeProject(const Path& folder, StringView name) {
            EXPECT_TRUE(CreateDirectories(folder.View()).has_value());
            WriteFile(folder / "project.xml", Format(R"(<project name="{}" startScene="main"/>)", name));
            return folder;
        }

        ProjectLibrary Library() const {
            return ProjectLibrary(_user, _bagi);
        }

        Vector<String> Names() const {
            Vector<String> names;
            for (const LibraryProject& project : Library().List()) {
                names.push_back(project.name);
            }
            return names;
        }

        TestTempFolder _root{"ProjectLibraryUnread"};
        Path _bagi = _root.Root() / "Bagi";
        Path _user = _root.Root() / "user";
        Path _file = _user / kProjectLibraryFile;
    };

    TEST_F(ProjectLibraryUnreadTest, AHeldListTakesNoWriteAndKeepsItsRowsForTheNextOne) {
        const Path old = MakeProject(_root.Root() / "old", "Old");
        const Path opened = MakeProject(_root.Root() / "opened", "Opened");
        MakeProject(_bagi / "k", "Kept");
        ASSERT_TRUE(Library().RecordOpened(old));
        const String stored = ReadFile(_file);
        LockedFile lock(_file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        EXPECT_FALSE(Library().RecordOpened(opened));
        String error;
        const Vector<LibraryProject> listed = Library().List(&error);
        EXPECT_FALSE(error.empty());
        ASSERT_EQ(listed.size(), 1u) << "the projects folder is listed all the same";
        EXPECT_EQ(listed.front().name, "Kept");

        lock.Unlock();
        EXPECT_EQ(ReadFile(_file), stored);
        ASSERT_TRUE(Library().RecordOpened(opened));
        EXPECT_EQ(Names(), (Vector<String>{String("Opened"), String("Old"), String("Kept")}));
    }

    TEST_F(ProjectLibraryUnreadTest, ABrokenListIsPutAsideBesideTheOlderCopy) {
        const Path folder = MakeProject(_bagi / "k", "K");
        ASSERT_TRUE(CreateDirectories(_user.View()).has_value());
        for (const char* text : {"{ first", "{ second"}) {
            WriteFile(_file, text);
            ASSERT_TRUE(Library().RecordOpened(folder));
        }
        EXPECT_EQ(ReadFile(_user / Format("{}.bad", kProjectLibraryFile)), "{ first");
        EXPECT_EQ(ReadFile(_user / Format("{}.bad.2", kProjectLibraryFile)), "{ second");
    }

    TEST_F(ProjectLibraryUnreadTest, TheOpenProjectThatWasNotRecordedIsRecordedLaterBesideTheOldRows) {
        const Path old = MakeProject(_root.Root() / "old", "Old");
        const Path open = MakeProject(_root.Root() / "open", "Open");
        ASSERT_TRUE(Library().RecordOpened(old));
        FileSystem files;
        ASSERT_TRUE(files.SetProjectFolder(open).has_value());
        ProjectsPanelModel model;
        model.SetFileSystem(files);
        model.SetLibrary(_user, _bagi);
        model.SetUnattended(true);
        LockedFile lock(_file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        model.Update();

        lock.Unlock();
        EXPECT_EQ(Names(), (Vector<String>{String("Old")}));
        model.RetryRecord(UserFileRetry::Clock::now() + UserFileRetry::kWait);
        EXPECT_EQ(Names(), (Vector<String>{String("Open"), String("Old")}));
    }

}  // namespace BECore::Tests
