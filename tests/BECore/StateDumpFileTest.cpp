// The dump file: what it keeps, and that anything else than a whole dump of this build and app is refused (Dump/StateDumpFile).

#include <BECore/Config/ContentVersion.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kApp = "TestApp";
        constexpr const char* kQuotedWhy = "a \"quoted\" <reason> & a\nsecond line";

        StateDump Sample() {
            StateDump dump;
            dump.app = String(kApp.data(), kApp.size());
            dump.unsaved.push_back({"tweens", kQuotedWhy});
            dump.unsaved.push_back({"held input", ""});
            return dump;
        }

        String SampleText() {
            const auto text = SerializeStateDump(Sample());
            EXPECT_TRUE(text.has_value());
            return text.value_or(String{});
        }

        std::expected<StateDump, StateDumpError> Parse(const String& text) {
            return ParseStateDump({reinterpret_cast<const uint8_t*>(text.data()), text.size()}, kApp);
        }

        /// SampleText() with the first @p from in it replaced by @p to
        String Changed(const String& from, const String& to) {
            String text = SampleText();
            const size_t at = text.find(from);
            EXPECT_NE(at, String::npos) << from.c_str();
            if (at != String::npos) {
                text.replace(at, from.size(), to);
            }
            return text;
        }

        void ExpectRefused(const std::expected<StateDump, StateDumpError>& read, StateDumpErrorKind kind, StringView said) {
            ASSERT_FALSE(read.has_value()) << "expected: " << said.data();
            EXPECT_EQ(read.error().kind, kind) << read.error().detail.c_str();
            EXPECT_NE(read.error().detail.find(said.data(), 0, said.size()), String::npos) << read.error().detail.c_str();
        }

        String Nested(const char* open, const char* close, size_t levels) {
            String text;
            for (size_t i = 0; i < levels; ++i) {
                text += open;
            }
            for (size_t i = 0; i < levels; ++i) {
                text += close;
            }
            return text;
        }

    }  // namespace

    TEST(StateDumpFileTest, AWrittenDumpReadsBackWithItsRows) {
        const TestTempFolder folder("state_dump");
        const String path = folder.PathOf("made/by/the/write/game.state.xml");

        const auto written = WriteStateDump(path, Sample());
        ASSERT_TRUE(written.has_value()) << written.error().detail.c_str();
        const auto read = ReadStateDump(path, kApp);
        ASSERT_TRUE(read.has_value()) << read.error().detail.c_str();

        EXPECT_EQ(read->app, String("TestApp"));
        ASSERT_EQ(read->unsaved.size(), 2u);
        EXPECT_EQ(read->unsaved[0].what, String("tweens"));
        EXPECT_EQ(read->unsaved[0].why, String(kQuotedWhy));
        EXPECT_EQ(read->unsaved[1].what, String("held input"));
        EXPECT_TRUE(read->unsaved[1].why.empty());
        EXPECT_FALSE(read->body.first_child());
    }

    TEST(StateDumpFileTest, ADumpOfAnotherFormatEngineContentOrAppIsRefusedByName) {
        const String content = Format("contentVersion=\"{}\"", kContentVersion);
        const String engine = Format("engineVersion=\"{}\"", kEngineVersion);
        constexpr StateDumpErrorKind kOther = StateDumpErrorKind::VersionMismatch;

        ExpectRefused(Parse(Changed("version=\"1\"", "version=\"2\"")), kOther, "format version 2, this build reads 1");
        ExpectRefused(Parse(Changed(engine, "engineVersion=\"0.0.1\"")), kOther, "by engine '0.0.1'");
        ExpectRefused(Parse(Changed(content, "contentVersion=\"1\"")), kOther, "content version 1");
        ExpectRefused(Parse(Changed("app=\"TestApp\"", "app=\"Chess\"")), kOther, "by the app 'Chess', this is 'TestApp'");
    }

    TEST(StateDumpFileTest, AMalformedOrMissingPartIsRefused) {
        constexpr StateDumpErrorKind kBad = StateDumpErrorKind::Invalid;

        ExpectRefused(Parse(""), kBad, "not one <stateDump>");
        ExpectRefused(Parse("plain text"), kBad, "not one <stateDump>");
        ExpectRefused(Parse("<save/>"), kBad, "not one <stateDump>");
        ExpectRefused(Parse(SampleText() + "<stateDump/>"), kBad, "not one <stateDump>");
        ExpectRefused(Parse(SampleText() + "tail"), kBad, "not one <stateDump>");
        ExpectRefused(Parse(Changed("version=\"1\"", "")), kBad, "no 'version'");
        ExpectRefused(Parse(Changed("version=\"1\"", "version=\"one\"")), kBad, "not a number");
        ExpectRefused(Parse(Changed("app=\"TestApp\"", "")), kBad, "no 'app'");
        ExpectRefused(Parse(Changed("app=\"TestApp\"", "app=\"TestApp\" app=\"TestApp\"")), kBad, "more than one 'app'");
        ExpectRefused(Parse(Changed("app=\"TestApp\"", "app=\"TestApp\" extra=\"1\"")), kBad, "unknown attribute 'extra'");
        ExpectRefused(Parse(Changed("<unsaved>", "<saved/><unsaved>")), kBad, "does not start with <unsaved>");
        ExpectRefused(Parse(Changed("</unsaved>", "</unsaved><more/>")), kBad, "unknown element <more>");
        ExpectRefused(Parse(Changed("</unsaved>", "</unsaved>words")), kBad, "holds a text");
        ExpectRefused(Parse(Changed("what=\"held input\"", "")), kBad, "no 'what'");
        ExpectRefused(Parse(Changed("</unsaved>", "<line/></unsaved>")), kBad, "something but empty <row>");
    }

    TEST(StateDumpFileTest, ATruncatedFileIsRefused) {
        const String text = SampleText();
        ExpectRefused(Parse(text.substr(0, text.size() / 2)), StateDumpErrorKind::Invalid, "not XML");
        ExpectRefused(Parse(text.substr(0, text.rfind('<'))), StateDumpErrorKind::Invalid, "not XML");
    }

    TEST(StateDumpFileTest, ATooDeepFileIsRefused) {
        const String deepElements = Nested("<a>", "</a>", kMaxStateDumpXmlDepth);
        ExpectRefused(Parse(Changed("</unsaved>", "</unsaved>" + deepElements)), StateDumpErrorKind::Invalid, "nested deeper");
        const String deepNodes = Nested("<node>", "</node>", kMaxStateDumpNodeDepth + 1);
        ExpectRefused(Parse(Changed("</unsaved>", "</unsaved>" + deepNodes)), StateDumpErrorKind::Invalid, "nested deeper");
    }

    TEST(StateDumpFileTest, AFileOverTheSizeIsNeitherWrittenNorRead) {
        const TestTempFolder folder("state_dump");
        const String path = folder.PathOf("big.state.xml");
        StateDump dump = Sample();
        dump.unsaved[0].why.assign(kMaxStateDumpBytes, 'x');

        const auto written = WriteStateDump(path, dump);
        ASSERT_FALSE(written.has_value());
        EXPECT_EQ(written.error().kind, StateDumpErrorKind::Invalid);
        EXPECT_FALSE(PathExists(Path(path)));

        WriteFile(Path(path), String(kMaxStateDumpBytes + 1, ' '));
        ExpectRefused(ReadStateDump(path, kApp), StateDumpErrorKind::Invalid, "over the");
    }

    TEST(StateDumpFileTest, OnlyAFileNamedAsADumpIsWrittenOrRead) {
        const TestTempFolder folder("state_dump");
        const String other = folder.Write("SceneConfig.xml", "<SceneManager/>");

        const auto written = WriteStateDump(other, Sample());
        ASSERT_FALSE(written.has_value());
        EXPECT_EQ(written.error().kind, StateDumpErrorKind::Invalid);
        EXPECT_EQ(ReadFile(Path(other)), String("<SceneManager/>"));
        ExpectRefused(ReadStateDump(other, kApp), StateDumpErrorKind::Invalid, ".state.xml");
        EXPECT_FALSE(IsStateDumpPath(folder.PathOf(".state.xml")));
        ExpectRefused(ReadStateDump(folder.PathOf("absent.state.xml"), kApp), StateDumpErrorKind::Disk, "absent.state.xml");
    }

    TEST(StateDumpFileTest, AQuotedTextIsCutBetweenCharactersAndOnOneLine) {
        String cyrillic = "a";  // one byte in front, so an even byte limit falls inside a two-byte letter
        for (size_t i = 0; i < ReaderLimits::kMaxQuotedValueBytes; ++i) {
            cyrillic += "\xD0\xB6";
        }
        const String quoted = QuoteStateDumpText(cyrillic);
        ASSERT_TRUE(StringView(quoted).ends_with("..."));
        EXPECT_EQ((quoted.size() - 3) % 2, 1u) << quoted.c_str();
        EXPECT_EQ(QuoteStateDumpText("first\nsecond\x7F"), "first?second?");
    }

}  // namespace BECore::Tests
