#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/Format/Format.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Telemetry/TelemetryScrubber.h>
#include <BECore/TelemetryTestSupport.h>
#include <Common/TempPath.h>
#include <SDL3/SDL_filesystem.h>
#include <gtest/gtest.h>

namespace BECore::Tests {
    namespace {

        /// The line of the piece that is a feedback; empty when the piece holds none
        StringView FeedbackLine(StringView bytes) {
            while (!bytes.empty()) {
                const StringView line = bytes.substr(0, bytes.find('\n'));
                bytes.remove_prefix(std::min(line.size() + 1, bytes.size()));
                if (line.starts_with("{\"event\":\"TelemetryFeedback\"")) {
                    return line;
                }
            }
            return {};
        }

        /// The record of a feedback as a receiver reads it
        struct Record {
            struct File {
                String name;
                uint32_t index = 0;
                uint64_t bytes = 0;
            };

            String text;
            String language;
            Vector<String> log;
            Vector<File> attachments;
        };

        String TextOf(JsonView value) {
            String text;
            EXPECT_TRUE(value.ReadText(text));
            return text;
        }

        Record ReadRecord(StringView line) {
            Record record;
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(line).has_value()) << "no record";
            if (line.empty()) {
                return record;
            }
            const auto data = JsonView(tape, 0).Find("data");
            EXPECT_TRUE(data.has_value());
            if (!data) {
                return record;
            }
            record.text = TextOf(*data->Find("text"));
            record.language = TextOf(*data->Find("language"));
            for (const JsonView entry : data->Find("log")->Items()) {
                record.log.push_back(TextOf(entry));
            }
            for (const JsonView entry : data->Find("attachments")->Items()) {
                record.attachments.push_back(Record::File{.name = TextOf(*entry.Find("name")),
                                                          .index = static_cast<uint32_t>(entry.Find("index")->AsInt64().value_or(0)),
                                                          .bytes = static_cast<uint64_t>(entry.Find("bytes")->AsInt64().value_or(0))});
            }
            return record;
        }

        PixelBuffer SomePixels() {
            return PixelBuffer{.width = 2, .height = 1, .rgba = Vector<uint8_t>(8, 0)};
        }

        class TelemetryFeedbackTest : public ::testing::Test {
        protected:
            void SetUp() override {
                LogEvent::Flush();  // what earlier tests logged belongs to nobody
            }

            void Open(Telemetry& telemetry, const TelemetryLimits& limits = {}, const Path& directory = {}) {
                UniquePtr<FakeTelemetryHost> host = MakeUnique<FakeTelemetryHost>();
                _host = host.get();
                telemetry.SetHost(std::move(host));
                telemetry.Open(MakeTelemetryOptions(_clock, limits, directory));
            }

            void OpenGranted(Telemetry& telemetry, const TelemetryLimits& limits = {}, const Path& directory = {}) {
                Open(telemetry, limits, directory);
                telemetry.SetConsent(TelemetryConsent::Granted);
            }

            /// A draft with a picture, as a form takes it
            static TelemetryFeedbackDraft Draft(Telemetry& telemetry) {
                TelemetryFeedbackDraft draft = telemetry.DraftFeedback();
                draft.screenshot = SomePixels();
                return draft;
            }

            void Deliver(Telemetry& telemetry) {
                constexpr int kEnough = 20;
                for (int i = 0; i < kEnough; ++i) {
                    telemetry.Update(_clock.now);
                }
            }

            /// The record of the newest piece that waits
            static Record SentRecord(const Telemetry& telemetry) {
                const Span<const TelemetryPiece> pieces = telemetry.GetSealedPieces();
                EXPECT_FALSE(pieces.empty());
                return pieces.empty() ? Record{} : ReadRecord(FeedbackLine(pieces.back().bytes));
            }

            static Vector<String> Names(const Record& record) {
                Vector<String> names;
                for (const Record::File& file : record.attachments) {
                    names.push_back(file.name);
                }
                return names;
            }

            TelemetryTestClock _clock;
            FakeTelemetryHost* _host = nullptr;  // the channel owns it
        };

    }  // namespace

    TEST_F(TelemetryFeedbackTest, TheFilesGoFirstThenTheRecordThatNamesThem) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        _host->state = "level 3";
        telemetry.AddFrame(FrameStats{}, "ru"_intern);
        LOG_INFO("the line before the report");
        LogEvent::Flush();
        telemetry.Send(TelemetryTestLevel{.level = 3});

        const TelemetryFeedbackDraft draft = Draft(telemetry);
        LOG_INFO("after the form opened");
        LogEvent::Flush();
        ASSERT_TRUE(telemetry.SendFeedback(draft, "  It froze here \n"));
        Deliver(telemetry);

        ASSERT_EQ(fake.delivered.size(), 4u) << "what was recorded before, the two files, the record";
        EXPECT_EQ(fake.delivered[1].kind, TelemetryPieceKind::Attachment);
        EXPECT_EQ(fake.delivered[2].kind, TelemetryPieceKind::Attachment);
        const Record record = ReadRecord(FeedbackLine(fake.delivered[3].bytes));
        EXPECT_EQ(StringView(record.text), "It froze here");
        EXPECT_EQ(StringView(record.language), "ru");
        ASSERT_FALSE(record.log.empty());
        EXPECT_EQ(StringView(record.log.back()), "[Info] the line before the report") << "the log of the moment the form opened";
        ASSERT_EQ(Names(record), (Vector<String>{"screenshot.png", "state.json"}));
        for (size_t i = 0; i < record.attachments.size(); ++i) {
            EXPECT_EQ(record.attachments[i].index, fake.delivered[i + 1].index);
            EXPECT_EQ(record.attachments[i].bytes, fake.delivered[i + 1].bytes.size());
        }
        EXPECT_EQ(StringView(fake.delivered[2].bytes), "{\"note\":\"level 3\"}");
        EXPECT_EQ(_host->sides, Vector<uint32_t>{kTelemetryScreenshotSide});
    }

    TEST_F(TelemetryFeedbackTest, WhatThereIsNotIsNotAttached) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        ASSERT_TRUE(telemetry.SendFeedback(telemetry.DraftFeedback(), "no state and no picture"));
        EXPECT_EQ(telemetry.GetSealedPieces().size(), 1u);
        EXPECT_TRUE(SentRecord(telemetry).attachments.empty());

        Telemetry bare;
        bare.Open(MakeTelemetryOptions(_clock));
        bare.SetConsent(TelemetryConsent::Granted);
        ASSERT_TRUE(bare.SendFeedback(Draft(bare), "no host"));
        EXPECT_TRUE(SentRecord(bare).attachments.empty());
    }

    TEST_F(TelemetryFeedbackTest, APictureTooLargeIsMadeSmallerAndThenLeftOut) {
        constexpr TelemetryLimits kLimits{.attachmentBytes = 100};
        Telemetry telemetry;
        OpenGranted(telemetry, kLimits);
        _host->largeBytes = 101;
        _host->smallBytes = 100;
        ASSERT_TRUE(telemetry.SendFeedback(Draft(telemetry), "smaller"));
        EXPECT_EQ(Names(SentRecord(telemetry)), Vector<String>{"screenshot.png"});
        EXPECT_EQ(SentRecord(telemetry).attachments[0].bytes, 100u);

        _host->smallBytes = 101;
        _host->sides.clear();
        ASSERT_TRUE(telemetry.SendFeedback(Draft(telemetry), "none"));
        EXPECT_TRUE(SentRecord(telemetry).attachments.empty());
        EXPECT_EQ(_host->sides, (Vector<uint32_t>{kTelemetryScreenshotSide, kTelemetrySmallScreenshotSide}));
        EXPECT_EQ(telemetry.GetDroppedCount(), 0u);
    }

    TEST_F(TelemetryFeedbackTest, AStateThatIsTooLargeOrNotWholeIsLeftOut) {
        constexpr TelemetryLimits kLimits{.attachmentBytes = 100};
        Telemetry telemetry;
        OpenGranted(telemetry, kLimits);
        TelemetryFeedbackDraft draft = telemetry.DraftFeedback();
        draft.state = Format("\"{}\"", String(100, 'x'));
        ASSERT_TRUE(telemetry.SendFeedback(draft, "large"));
        draft.state = "{\"board\":[1,";
        ASSERT_TRUE(telemetry.SendFeedback(draft, "half"));
        for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
            EXPECT_EQ(piece.kind, TelemetryPieceKind::Events);
        }
        EXPECT_TRUE(SentRecord(telemetry).attachments.empty());
    }

    TEST_F(TelemetryFeedbackTest, NothingIsTakenWithoutConsentOrText) {
        Telemetry telemetry;
        Open(telemetry);
        EXPECT_FALSE(telemetry.CanTakeFeedback());
        _host->state = "secret";
        EXPECT_TRUE(telemetry.DraftFeedback().state.empty());
        EXPECT_FALSE(telemetry.SendFeedback(Draft(telemetry), "not asked"));
        telemetry.SetConsent(TelemetryConsent::Denied);
        EXPECT_FALSE(telemetry.SendFeedback(Draft(telemetry), "denied"));
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());

        telemetry.SetConsent(TelemetryConsent::Granted);
        EXPECT_TRUE(telemetry.CanTakeFeedback());
        EXPECT_FALSE(telemetry.SendFeedback(Draft(telemetry), " \n\t"));
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());

        Telemetry suppressed;
        suppressed.SetSuppressed(true);
        OpenGranted(suppressed);
        EXPECT_FALSE(suppressed.CanTakeFeedback());
        EXPECT_FALSE(suppressed.SendFeedback(Draft(suppressed), "a tool drives this run"));
        EXPECT_TRUE(suppressed.GetSealedPieces().empty());
    }

    TEST_F(TelemetryFeedbackTest, AFeedbackGivenOfflineIsSentOnceByALaterRun) {
        TestTempFolder folder{"telemetry_feedback"};
        const Path save{folder.PathOf("save")};
        {
            Telemetry telemetry;
            OpenGranted(telemetry, {}, save);
            ASSERT_TRUE(telemetry.SendFeedback(Draft(telemetry), "offline"));
        }
        {
            Telemetry telemetry;
            Open(telemetry, {}, save);
            FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
            Deliver(telemetry);
            ASSERT_EQ(fake.delivered.size(), 2u);
            EXPECT_EQ(fake.delivered[0].kind, TelemetryPieceKind::Attachment);
            EXPECT_EQ(StringView(ReadRecord(FeedbackLine(fake.delivered[1].bytes)).text), "offline");
        }
        Telemetry telemetry;
        Open(telemetry, {}, save);
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());
    }

    TEST_F(TelemetryFeedbackTest, ARecordWithAFullLogFitsAPiece) {
        constexpr TelemetryLimits kLimits{.pieceBytes = 2048};
        Telemetry telemetry;
        OpenGranted(telemetry, kLimits);
        for (size_t i = 0; i < kTelemetryLogLines; ++i) {
            LOG_INFO("{} {}", i, String(kTelemetryLogLineBytes, 'x'));
        }
        LogEvent::Flush();
        ASSERT_TRUE(telemetry.SendFeedback(telemetry.DraftFeedback(), "full"));
        EXPECT_LE(telemetry.GetSealedPieces().back().bytes.size(), kLimits.pieceBytes);
        const Record record = SentRecord(telemetry);
        ASSERT_FALSE(record.log.empty());
        EXPECT_LT(record.log.size(), kTelemetryLogLines);
        EXPECT_TRUE(StringView(record.log.back()).starts_with(Format("[Info] {} x", kTelemetryLogLines - 1))) << "the oldest lines give way";
        EXPECT_EQ(telemetry.GetDroppedCount(), 0u);
    }

    TEST_F(TelemetryFeedbackTest, ALongTextIsCutAtTheEndOfACharacter) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        String text = "a";
        while (text.size() <= kMaxTelemetryFeedbackTextBytes) {
            text += "\xD0\xB6";  // two bytes a letter, so the bound falls inside one
        }
        ASSERT_TRUE(telemetry.SendFeedback(telemetry.DraftFeedback(), text));
        EXPECT_EQ(StringView(SentRecord(telemetry).text), StringView(text).substr(0, kMaxTelemetryFeedbackTextBytes - 1));
    }

    TEST_F(TelemetryFeedbackTest, AFeedbackThatCannotBeWrittenIsNotTaken) {
        TestTempFolder folder{"telemetry_feedback"};
        const Path save{folder.PathOf("save")};
        Telemetry telemetry;
        OpenGranted(telemetry, {}, save);
        // A folder where the run's first piece would be: its write fails, on every system
        const Path piece = save / TelemetrySpool::kFolderName / StringView(Format("{:012}-{}-{:010}.jsonl", telemetry.GetStartedUnixSeconds(), telemetry.GetStreamId(), 0));
        ASSERT_TRUE(CreateDirectories(piece).has_value());

        EXPECT_FALSE(telemetry.SendFeedback(telemetry.DraftFeedback(), "the disk is full"));
        EXPECT_TRUE(telemetry.GetSealedPieces().empty()) << "what the form calls failed is not sent from memory";
        EXPECT_EQ(telemetry.GetDroppedCount(), 0u);
        ASSERT_TRUE(telemetry.SendFeedback(telemetry.DraftFeedback(), "again"));

        _host->state = "level 3";
        ASSERT_TRUE(telemetry.SendFeedback(Draft(telemetry), "accepted with files"));
        const size_t accepted = telemetry.GetSealedPieces().size();
        telemetry.Send(TelemetryTestLevel{.level = 3});
        // After the last sealed piece: the open one, the picture, the state, then the record
        const uint32_t open = telemetry.GetSealedPieces().back().index + 1;
        const auto fileOf = [&](uint32_t index, StringView extension) {
            return save / TelemetrySpool::kFolderName / StringView(Format("{:012}-{}-{:010}{}", telemetry.GetStartedUnixSeconds(), telemetry.GetStreamId(), index, extension));
        };
        ASSERT_TRUE(CreateDirectories(fileOf(open + 3, TelemetrySpool::kPieceExtension)).has_value());

        EXPECT_FALSE(telemetry.SendFeedback(Draft(telemetry), "full again"));
        EXPECT_EQ(telemetry.GetSealedPieces().size(), accepted + 1) << "what was accepted and the open piece stay";
        EXPECT_EQ(telemetry.GetSealedPieces().back().index, open);
        for (const uint32_t index : {open + 1, open + 2}) {
            EXPECT_FALSE(GetFileInfo(fileOf(index, TelemetrySpool::kAttachmentExtension)).has_value()) << index;
        }
        size_t attachments = 0;
        for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
            if (piece.kind == TelemetryPieceKind::Attachment) {
                ++attachments;
                EXPECT_TRUE(GetFileInfo(fileOf(piece.index, TelemetrySpool::kAttachmentExtension)).has_value()) << piece.index;
            }
        }
        EXPECT_EQ(attachments, 2u) << "the files of the accepted feedback";
    }

    // On Windows the state of an app names the home folder with its backslashes doubled
    TEST(TelemetryScrubberTest, AJsonTextStaysValidJson) {
        constexpr StringView kHome = R"(C:\Users\Somebody)";
        for (const StringView text : {StringView(R"({"file":"C:\\Users\\Somebody\\save"})"), StringView(R"({"text":"open \"x?token=abc\" now"})")}) {
            const String scrubbed = ScrubTelemetryText(text, kHome);
            EXPECT_EQ(StringView(scrubbed).find("Somebody"), StringView::npos) << scrubbed.c_str();
            EXPECT_EQ(StringView(scrubbed).find("abc"), StringView::npos) << scrubbed.c_str();
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(scrubbed).has_value()) << scrubbed.c_str();
        }
    }

    TEST_F(TelemetryFeedbackTest, TheTextTheLogAndTheStatePassTheScrubber) {
        const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
        ASSERT_NE(home, nullptr);
        Telemetry telemetry;
        OpenGranted(telemetry);
        const StringView folder = StringView(home).substr(0, StringView(home).size() - 1);  // without the separator SDL ends it with
        _host->state = Format("{}save token=s3cret", home);
        LOG_INFO("open {}level?token=s3cret", home);
        LogEvent::Flush();
        ASSERT_TRUE(telemetry.SendFeedback(Draft(telemetry), Format("see {}notes, BAGI_MCP_TOKEN=s3cret", home)));

        for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
            EXPECT_EQ(StringView(piece.bytes).find("s3cret"), StringView::npos) << piece.bytes.c_str();
            EXPECT_EQ(StringView(piece.bytes).find(folder), StringView::npos) << piece.bytes.c_str();
        }
        // The separator after the folder stays as the system writes it
        EXPECT_EQ(SentRecord(telemetry).text, Format("see ~{}notes, BAGI_MCP_TOKEN=***", StringView(home).back()));
        EXPECT_EQ(Names(SentRecord(telemetry)).size(), 2u) << "a scrubbed state is still whole";
    }

}  // namespace BECore::Tests
