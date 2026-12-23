#include <Common/Printers.h>
#include <CoreSDL/SDLWebPost.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kGoodPath = "/matches/0123456789abcdef0123456789abcdef/0";

    }  // namespace

    TEST(WebPostTest, TheDesktopCannotPost) {
        EXPECT_FALSE(WebPostIsAvailable());
        const auto started = WebPostStart(kGoodPath, "{\"event\":\"start\"}\n", "application/x-ndjson");
        ASSERT_FALSE(started.has_value());
        EXPECT_EQ(started.error(), "unavailable");
    }

    TEST(WebPostTest, ARefusalNamesItsCauseOnEveryPlatform) {
        EXPECT_EQ(WebPostStart("matches/x", "", "").error(), "bad path");
        const String tooLarge(kWebPostMaxBodyBytes + 1, 'x');
        EXPECT_EQ(WebPostStart(kGoodPath, tooLarge, "").error(), "body too large");
        const String longType(kWebPostMaxContentTypeBytes + 1, 't');
        EXPECT_EQ(WebPostStart(kGoodPath, "", longType).error(), "bad content type");
        // the largest body and an empty one pass the checks and meet only the platform
        const String largest(kWebPostMaxBodyBytes, 'x');
        EXPECT_EQ(WebPostStart(kGoodPath, largest, "").error(), "unavailable");
        EXPECT_EQ(WebPostStart(kGoodPath, "", "").error(), "unavailable");
    }

    TEST(WebPostTest, BytesAreRefusedAsATextIs) {
        const Vector<uint8_t> bytes{0x89, 0x00, 0xff};
        EXPECT_EQ(WebPostStartBytes("matches/x", bytes, "").error(), "bad path");
        const Vector<uint8_t> tooLarge(kWebPostMaxBodyBytes + 1, 0);
        EXPECT_EQ(WebPostStartBytes(kGoodPath, tooLarge, "").error(), "body too large");
        const String longType(kWebPostMaxContentTypeBytes + 1, 't');
        EXPECT_EQ(WebPostStartBytes(kGoodPath, bytes, longType).error(), "bad content type");
        EXPECT_EQ(WebPostStartBytes(kGoodPath, bytes, "").error(), "unavailable");
    }

    TEST(WebPostTest, ThePathRuleAcceptsAPathOfThisOrigin) {
        EXPECT_TRUE(IsWebPostPathValid(kGoodPath));
        EXPECT_TRUE(IsWebPostPathValid("/"));
        EXPECT_TRUE(IsWebPostPathValid("/a.b/c?d=1"));
        EXPECT_TRUE(IsWebPostPathValid(Format("/{}", String(kWebPostMaxPathBytes - 1, 'a'))));
    }

    TEST(WebPostTest, ThePathRuleRefusesAnythingElse) {
        EXPECT_FALSE(IsWebPostPathValid(""));
        EXPECT_FALSE(IsWebPostPathValid("matches/x"));
        EXPECT_FALSE(IsWebPostPathValid("//host/x"));
        EXPECT_FALSE(IsWebPostPathValid("http://x/y"));
        EXPECT_FALSE(IsWebPostPathValid("javascript:alert(1)"));
        EXPECT_FALSE(IsWebPostPathValid("/a b"));
        EXPECT_FALSE(IsWebPostPathValid("/a\tb"));
        EXPECT_FALSE(IsWebPostPathValid("/a\nb"));
        EXPECT_FALSE(IsWebPostPathValid(StringView("/a\0b", 4)));
        EXPECT_FALSE(IsWebPostPathValid("/a\x7f"));
        EXPECT_FALSE(IsWebPostPathValid("/a\\b"));
        EXPECT_FALSE(IsWebPostPathValid("/a/../b"));
        EXPECT_FALSE(IsWebPostPathValid("/.."));
        EXPECT_FALSE(IsWebPostPathValid("/\xc3\xa9"));
        EXPECT_FALSE(IsWebPostPathValid(Format("/{}", String(kWebPostMaxPathBytes, 'a'))));
    }

    TEST(WebPostTest, PollingNothingOrAnUnknownIdIsFailedAndDoesNotCrash) {
        for (const WebPostId id : {WebPostId{0}, WebPostId{1}, WebPostId{4242}, WebPostId{0xFFFFFFFFu}}) {
            const WebPostResult result = WebPostPoll(id);
            EXPECT_EQ(result.status, WebPostStatus::Failed) << id;
            EXPECT_EQ(result.httpStatus, 0) << id;
        }
    }

    TEST(WebPostTest, ADefaultResultIsUnavailable) {
        const WebPostResult result;
        EXPECT_EQ(result.status, WebPostStatus::Unavailable);
        EXPECT_EQ(result.httpStatus, 0);
    }

}  // namespace BECore::Tests
