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

        TEST_F(ProjectLibraryTest, OriginStaysOverAnOpenAndUnknownKeysAreWrittenBack) {
            const Path folder = MakeProject(_bagi / "k", "K");
            ASSERT_TRUE(CreateDirectories(_user.View()).has_value());
            WriteFile(_user / kProjectLibraryFile,
                      Format(R"({{"later":[1],"projects":[{{"folder":"{}","mine":true,"origin":{{"project":"K","build":4,"sha256":"a","machine":"mac","madeAt":"t","files":2}}}}]}})", folder.View()));

            ProjectLibrary library = Library();
            ASSERT_TRUE(library.RecordOpened(folder).has_value());
            EXPECT_EQ(library.FindBuild(4), Optional<Path>(folder));
            EXPECT_FALSE(library.FindBuild(5));
            const Vector<LibraryProject> listed = library.List();
            ASSERT_EQ(listed.size(), 1u);
            ASSERT_TRUE(listed.front().origin);
            EXPECT_EQ(listed.front().origin->machine, "mac");

            const auto text = ReadTextFile((_user / kProjectLibraryFile).View());
            ASSERT_TRUE(text.has_value());
            EXPECT_NE(text->find("\"later\""), String::npos);
            EXPECT_NE(text->find("\"mine\""), String::npos);
            EXPECT_NE(text->find("\"files\""), String::npos);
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
