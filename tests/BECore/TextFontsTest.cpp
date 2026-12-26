#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Text/TextFonts.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TextTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMissingFontPath = "assets/fonts/NoSuchFont.ttf";

        FontChainPaths Paths(std::initializer_list<const char*> files) {
            FontChainPaths paths;
            for (const char* file : files) {
                paths.fonts[paths.size].path = PoolString::Intern(file);
                ++paths.size;
            }
            return paths;
        }

    }  // namespace

    class TextFontsTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(TextFontsTest, AFallbackThatDoesNotLoadIsLoggedAndLeftOut) {
        const LogRecorder log;
        TextFonts fonts;

        EXPECT_TRUE(fonts.Load(Paths({kDefaultFontPath, kMissingFontPath, kIconFontPath})));

        ASSERT_EQ(fonts.GetChain().Size(), 2u);
        EXPECT_EQ(&fonts.GetChain().Primary(), fonts.GetPrimary());
        EXPECT_NE(fonts.GetChain().GetFont(1).FindGlyph(kIconCodePoint), 0u);
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {kMissingFontPath}), nullptr);
    }

    TEST_F(TextFontsTest, AChainWithoutItsPrimaryIsEmpty) {
        TextFonts fonts;
        ASSERT_TRUE(fonts.Load(Paths({kDefaultFontPath})));
        const uint32_t loads = fonts.GetLoadCount();

        EXPECT_FALSE(fonts.Load(Paths({kMissingFontPath, kDefaultFontPath})));

        EXPECT_TRUE(fonts.GetChain().Empty());
        EXPECT_EQ(fonts.GetPrimary(), nullptr);
        EXPECT_GT(fonts.GetLoadCount(), loads);
    }

    TEST_F(TextFontsTest, TheShippedFacesLeaveTheCodePointsOfTheIconsToTheIconFont) {
        const auto icons = LoadTestFont(kIconFontPath);
        ASSERT_TRUE(icons);
        // Of the files of the shipped families; Inter and JetBrains Mono, which are of no family, do draw glyphs of their own there
        const TextSettings settings = TextSettings::FromConfig(CoreManager::GetConfigManager().GetConfig(ConfigNames::text));
        ASSERT_FALSE(settings.families.empty());

        for (const FontFamily& family : settings.families) {
            for (const FontFace& face : family.faces) {
                if (face.path == PoolString::Intern(kIconFontPath)) {
                    continue;
                }
                const auto font = LoadTestFont(face.path.CStr());
                ASSERT_TRUE(font);
                size_t shadowed = 0;
                for (char32_t codePoint = 0xE000; codePoint <= 0xF8FF; ++codePoint) {
                    shadowed += icons->FindGlyph(codePoint) != 0 && font->FindGlyph(codePoint) != 0 ? 1 : 0;
                }
                EXPECT_EQ(shadowed, 0u) << face.path.CStr();
            }
        }
    }

}  // namespace BECore::Tests
