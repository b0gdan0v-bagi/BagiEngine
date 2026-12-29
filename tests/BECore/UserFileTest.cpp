#include <BECore/Control/JsonTape.h>
#include <Common/LockedFile.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/EditorUserFile.h>
#include <Widgets/EditorLayout/LayoutStore.h>
#include <Widgets/EditorLayout/UserFile.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kStored = R"({"version":1,"fontScale":1.5,"externalEditor":"code {file}"})";
        constexpr StringView kGarbage = "{ half a fi";

        class UserFileTest : public ::testing::Test {
        protected:
            [[nodiscard]] Path PathOf(const char* name) const {
                return _folder.Root() / name;
            }

            /// Changes the grid of @p settings and saves
            static bool SaveWithTheGrid(EditorSettings& settings) {
                EditorPreferences preferences = settings.GetPreferences();
                preferences.viewportGrid = true;
                settings.SetPreferences(preferences);
                return settings.SavePreferences();
            }

            TestTempFolder _folder{"UserFile"};
        };

        TEST_F(UserFileTest, AbsentTextAndAFileOverTheBoundAreToldApart) {
            EXPECT_EQ(ReadUserFile(PathOf("none.json")).state, UserFileState::Absent);
            EXPECT_EQ(ReadUserFile(PathOf("none") / "none.json").state, UserFileState::Absent) << "a folder that is not there holds no name";

            WriteFile(PathOf("bom.json"), "\xEF\xBB\xBF{}");
            const UserFileRead read = ReadUserFile(PathOf("bom.json"));
            EXPECT_EQ(read.state, UserFileState::Text);
            EXPECT_EQ(read.text, "{}");

            const UserFileRead over = ReadUserFile(PathOf("bom.json"), 1);
            EXPECT_EQ(over.state, UserFileState::Broken);
            EXPECT_FALSE(over.error.empty());
        }

        TEST_F(UserFileTest, AHeldFileIsUnreadableAndNotAbsent) {
            const Path file = PathOf("held.json");
            WriteFile(file, "{}");
            const LockedFile lock(file);
            if (!lock.IsLocked()) {
                GTEST_SKIP() << kCannotLockMessage;
            }
            const UserFileRead read = ReadUserFile(file);
            EXPECT_EQ(read.state, UserFileState::Unreadable);
            EXPECT_FALSE(read.error.empty());
        }

        TEST_F(UserFileTest, ATextThatIsNoObjectIsBroken) {
            WriteFile(PathOf("garbage.json"), kGarbage);
            String text;
            JsonTape tape;
            EXPECT_EQ(ReadEditorJsonFile(PathOf("garbage.json"), text, tape), UserFileState::Broken);
        }

        TEST_F(UserFileTest, AnOlderCopyStaysAndTheNextTakesTheNextName) {
            const Path file = PathOf("preferences.json");
            WriteFile(file, kGarbage);
            WriteFile(PathOf("preferences.json.bad"), "the earlier text");
            ASSERT_TRUE(WriteEditorJsonFile(file, JsonMemberMap{}));
            EXPECT_EQ(ReadFile(PathOf("preferences.json.bad")), "the earlier text");
            EXPECT_EQ(ReadFile(PathOf("preferences.json.bad.2")), kGarbage);
        }

        TEST_F(UserFileTest, WithEveryCopyNameTakenTheFileIsLeftAsItIs) {
            const Path file = PathOf("preferences.json");
            WriteFile(file, kGarbage);
            for (int number = 1; number <= kMaxBadCopies; ++number) {
                WriteFile(BadCopyPath(file, number), "kept");
            }
            const std::expected<void, String> written = WriteEditorJsonFile(file, JsonMemberMap{});
            ASSERT_FALSE(written);
            EXPECT_FALSE(written.error().empty());
            EXPECT_EQ(ReadFile(file), kGarbage);
        }

        TEST_F(UserFileTest, SettingsHeldAtLoadAreMergedOntoAndNotMovedAside) {
            const Path file = PathOf("preferences.json");
            WriteFile(file, kStored);
            EditorSettings settings(_folder.Root());
            {
                const LockedFile lock(file);
                if (!lock.IsLocked()) {
                    GTEST_SKIP() << kCannotLockMessage;
                }
                settings.Load();
            }
            EXPECT_EQ(settings.GetPreferences(), EditorPreferences{});
            ASSERT_TRUE(SaveWithTheGrid(settings)) << settings.GetLastSaveError().c_str();
            EXPECT_FALSE(PathExists(PathOf("preferences.json.bad")));

            EditorSettings reader(_folder.Root());
            reader.Load();
            EXPECT_TRUE(reader.GetPreferences().viewportGrid);
            EXPECT_FLOAT_EQ(reader.GetPreferences().fontScale, 1.5f);
            EXPECT_EQ(reader.GetPreferences().externalEditor, "code {file}");
        }

        TEST_F(UserFileTest, SettingsHeldAtTheSaveAreRefusedAndLeftAsTheyAre) {
            const Path file = PathOf("preferences.json");
            WriteFile(file, kStored);
            EditorSettings settings(_folder.Root());
            settings.Load();
            {
                const LockedFile lock(file);
                if (!lock.IsLocked()) {
                    GTEST_SKIP() << kCannotLockMessage;
                }
                EXPECT_FALSE(SaveWithTheGrid(settings));
                EXPECT_NE(settings.GetLastSaveError().find("preferences.json"), String::npos) << settings.GetLastSaveError().c_str();
            }
            EXPECT_EQ(ReadFile(file), kStored);
            EXPECT_FALSE(PathExists(PathOf("preferences.json.bad")));
        }

        TEST_F(UserFileTest, ALayoutThatCannotBeReadIsNotReplaced) {
            LayoutStore layouts(_folder.Root());
            ASSERT_TRUE(layouts.Save("Wide", "the first"));
            const Path file = _folder.Root() / kLayoutsFolderName / "Wide.ini";
            {
                const LockedFile lock(file);
                if (!lock.IsLocked()) {
                    GTEST_SKIP() << kCannotLockMessage;
                }
                EXPECT_FALSE(layouts.Save("Wide", "the second"));
            }
            EXPECT_EQ(ReadFile(file), "the first");
        }

    }  // namespace

}  // namespace BECore::Tests
