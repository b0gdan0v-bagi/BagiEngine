#include <BECore/File/HomeFolder.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    namespace {

        /// The home folder of a process that has these two variables
        Path HomeOf(StringView userProfile, StringView home) {
            return HomeFolder([&](StringView name) -> StringView {
                if (name == "USERPROFILE") {
                    return userProfile;
                }
                return name == "HOME" ? home : StringView();
            });
        }

    }  // namespace

    TEST(HomeFolderTest, TheVariableOfThePlatformComesFirstAndAnEmptyOneIsUnset) {
#ifdef _WIN32
        EXPECT_EQ(HomeOf("C:\\Users\\a", "C:/msys/home/a").View(), "C:/Users/a");
#else
        EXPECT_EQ(HomeOf("C:\\Users\\a", "/home/a").View(), "/home/a");
#endif
        EXPECT_EQ(HomeOf("", "/home/a").View(), "/home/a");
        EXPECT_TRUE(HomeOf("", "").Empty());
    }

    TEST(HomeFolderTest, ExpandHomeReplacesALeadingTilde) {
        const Path home("/home/a");

        EXPECT_EQ(ExpandHome("~", home).View(), "/home/a");
        EXPECT_EQ(ExpandHome("~/", home).View(), "/home/a");
        EXPECT_EQ(ExpandHome("~/b/c.txt", home).View(), "/home/a/b/c.txt");
        EXPECT_EQ(ExpandHome("~//b", home).View(), "/home/a/b");
#ifdef _WIN32
        EXPECT_EQ(ExpandHome("~\\b", home).View(), "/home/a/b");
#else
        EXPECT_EQ(ExpandHome("~\\b", home).View(), "~\\b");
#endif
    }

    TEST(HomeFolderTest, ExpandHomeLeavesEveryOtherText) {
        const Path home("/home/a");

        for (const StringView text : {StringView(""), StringView("~user"), StringView("~user/b"), StringView("a/~/b"), StringView("/etc/a"), StringView("b")}) {
            EXPECT_EQ(ExpandHome(text, home).View(), text);
        }
        EXPECT_EQ(ExpandHome("~/b", Path()).View(), "~/b");
    }

}  // namespace BECore::Tests
