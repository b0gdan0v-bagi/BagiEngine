#include <BECore/File/File.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Projects/ProjectFolders.h>
#include <Widgets/Projects/ProjectLibrary.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ProjectLibraryTest : public ::testing::Test {
        protected:
            Path MakeProject(const Path& folder, StringView name) {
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

            TestTempFolder _root{"ProjectLibrary"};
            Path _bagi = _root.Root() / "Bagi";
            Path _user = _root.Root() / "user";
        };

        TEST_F(ProjectLibraryTest, ListHoldsTheProjectsFolderAndWhatWasOpenedElsewhereLastFirst) {
            const Path second = MakeProject(_bagi / "b", "Beta");
            MakeProject(_bagi / "a", "Alpha");
            MakeProject(_bagi / ".bagi-get-1234", "Half");
            ASSERT_TRUE(CreateDirectories((_bagi / "empty").View()).has_value());
            const Path elsewhere = MakeProject(_root.Root() / "Коровани", "Коровани");

            ProjectLibrary library = Library();
            ASSERT_TRUE(library.RecordOpened(second).has_value());
            ASSERT_TRUE(library.RecordOpened(elsewhere).has_value());
            EXPECT_EQ(Names(), (Vector<String>{String("Коровани"), String("Beta"), String("Alpha")}));
            // The same folder with a trailing separator is the same project
            ASSERT_TRUE(library.RecordOpened(Path(Format("{}/", second.View()))).has_value());
            EXPECT_EQ(Names(), (Vector<String>{String("Beta"), String("Коровани"), String("Alpha")}));

            RemoveDirectory(elsewhere);
            EXPECT_EQ(Names(), (Vector<String>{String("Beta"), String("Alpha")}));
        }

        TEST_F(ProjectLibraryTest, TwoLibrariesOverOneUserFolderKeepEachOthersRecords) {
            // Outside the projects folder, so only the record lists them
            const Path alpha = MakeProject(_root.Root() / "a", "Alpha");
            const Path beta = MakeProject(_root.Root() / "b", "Beta");
            const Path gamma = MakeProject(_root.Root() / "c", "Gamma");
            ProjectLibrary first = Library();
            ProjectLibrary second = Library();

            ASSERT_TRUE(first.RecordOpened(alpha).has_value());
            ASSERT_TRUE(second.RecordOpened(beta).has_value());
            ASSERT_TRUE(first.RecordOpened(gamma).has_value());

            EXPECT_EQ(Names(), (Vector<String>{String("Gamma"), String("Beta"), String("Alpha")}));
        }

        TEST_F(ProjectLibraryTest, UnknownKeysOfTheListAreWrittenBack) {
            const Path folder = MakeProject(_bagi / "k", "K");
            ASSERT_TRUE(CreateDirectories(_user.View()).has_value());
            WriteFile(_user / kProjectLibraryFile, Format(R"({{"later":[1],"projects":[{{"folder":"{}","mine":true}}]}})", folder.View()));

            ASSERT_TRUE(Library().RecordOpened(folder).has_value());

            const String text = ReadFile(_user / kProjectLibraryFile);
            EXPECT_NE(text.find("\"later\""), String::npos);
            EXPECT_NE(text.find("\"mine\""), String::npos);
        }

        TEST_F(ProjectLibraryTest, TheBuildOfAFolderIsItsOwnRecordAndMovesWithIt) {
            const Path fetched = MakeProject(_root.Root() / "elsewhere", "K");
            ProjectLibrary library = Library();
            ASSERT_TRUE(library.RecordBuild(fetched, {"K", 4, "a", "mac", "t", "f", "s"}).has_value());
            EXPECT_EQ(library.FindBuild(4), Optional<Path>(fetched));
            EXPECT_FALSE(library.FindBuild(5));

            const Path moved = _bagi / "moved";
            ASSERT_TRUE(CreateDirectories(_bagi.View()).has_value());
            ASSERT_TRUE(RenameFile(fetched.View(), moved.View()).has_value());
            EXPECT_EQ(library.FindBuild(4), Optional<Path>(moved));
            const Vector<LibraryProject> listed = library.List();
            ASSERT_EQ(listed.size(), 1u);
            ASSERT_TRUE(listed.front().record);
            EXPECT_EQ(listed.front().record->machine, "mac");

            // Another project at the place of a fetched one is not that build
            RemoveDirectory(moved);
            MakeProject(moved, "Other");
            EXPECT_FALSE(library.FindBuild(4));
        }

        TEST_F(ProjectLibraryTest, ABuildRecordedWhereNoListCanBeWrittenIsStillRecorded) {
            const Path folder = MakeProject(_bagi / "k", "K");
            ProjectLibrary library(Path(), _bagi);

            EXPECT_TRUE(library.RecordBuild(folder, {"K", 4, "a", "mac", "t", "f", "s"}).has_value());

            EXPECT_EQ(library.FindBuild(4), Optional<Path>(folder));
        }

        TEST_F(ProjectLibraryTest, BrokenFileIsPutAsideByTheFirstWriteAndNotByAReading) {
            const Path folder = MakeProject(_bagi / "k", "K");
            ASSERT_TRUE(CreateDirectories(_user.View()).has_value());
            const Path file = _user / kProjectLibraryFile;
            const Path bad(Format("{}.bad", file.View()));
            WriteFile(file, "{ nonsense");

            ProjectLibrary library = Library();
            EXPECT_EQ(library.List().size(), 1u);
            EXPECT_FALSE(GetFileInfo(bad.View()));
            ASSERT_TRUE(library.RecordOpened(folder).has_value());
            const auto kept = ReadTextFile(bad.View());
            ASSERT_TRUE(kept.has_value());
            EXPECT_EQ(*kept, "{ nonsense");
            EXPECT_EQ(library.List().size(), 1u);
        }

        TEST_F(ProjectLibraryTest, NameOfAServerMakesNoPathOutOfItsFolder) {
            EXPECT_EQ(FolderNameOf("../x"), "-x");
            EXPECT_EQ(FolderNameOf("a/b\\c"), "a-b-c");
            EXPECT_TRUE(FolderNameOf("..").empty());
            EXPECT_TRUE(FolderNameOf("  ").empty());
        }

    }  // namespace

}  // namespace BECore::Tests
