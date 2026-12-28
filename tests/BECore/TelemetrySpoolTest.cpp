#include <BECore/File/File.h>
#include <BECore/Format/Format.h>
#include <BECore/Save/SaveStorage.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/TelemetryTestSupport.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <gtest/gtest.h>

namespace BECore::Tests {
    namespace {

        constexpr TelemetryLimits kSmallPieces{.pieceBytes = 512};

        Optional<uint32_t> Attach(Telemetry& telemetry, StringView bytes) {
            return telemetry.Attach({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
        }

        /// Bytes that are no text: a zero, line ends and bytes above ASCII
        const StringView kBlock("\x89PNG\r\n\0\xff\n", 9);

        /// The name of a file of a run that began @p seconds before the one at @p started, recent enough to be kept
        String EarlierName(int64_t started, int seconds, StringView suffix) {
            return Format("{:012}{}", started - seconds, suffix);
        }

        class TelemetrySpoolTest : public ::testing::Test {
        protected:
            /// A channel over the test's save folder, as the next run of the app has it
            void Open(Telemetry& telemetry, const TelemetryLimits& limits = {}) {
                telemetry.Open(MakeTelemetryOptions(_clock, limits, _save));
            }

            void OpenGranted(Telemetry& telemetry, const TelemetryLimits& limits = {}) {
                Open(telemetry, limits);
                telemetry.SetConsent(TelemetryConsent::Granted);
            }

            static void SendLevels(Telemetry& telemetry, int count) {
                for (int i = 0; i < count; ++i) {
                    telemetry.Send(TelemetryTestLevel{.level = i});
                }
            }

            /// Updates until the channel has handed every piece to the receiver
            void Deliver(Telemetry& telemetry) {
                constexpr int kEnough = 100;
                for (int i = 0; i < kEnough; ++i) {
                    telemetry.Update(_clock.now);
                }
            }

            Path Channel(StringView name = {}) const {
                const Path channel = _save / TelemetrySpool::kFolderName;
                return name.empty() ? channel : channel / name;
            }

            /// The names of the files of the channel's folder, sorted
            Vector<String> Files() const {
                Vector<String> names;
                if (PathExists(Channel())) {
                    EXPECT_TRUE(WalkDirectory(Channel(), WalkMode::Folder, [&names](StringView name, FileKind) {
                                    names.emplace_back(name.data(), name.size());
                                    return true;
                                }).has_value());
                }
                eastl::sort(names.begin(), names.end());
                return names;
            }

            Vector<String> PieceFiles() const {
                Vector<String> names = Files();
                names.erase(eastl::remove_if(names.begin(), names.end(), [](const String& name) { return StringView(name) == TelemetrySpool::kStateFileName; }), names.end());
                return names;
            }

            /// A folder under the temp name of the state file fails every write of the state and nothing else
            void BlockStateWrites() {
                MakeDirectory(Channel(kStateTemp));
            }

            void UnblockStateWrites() {
                RemoveDirectory(Channel(kStateTemp));
            }

            /// The consent the next run of the app reads
            TelemetryConsent NextRunConsent() {
                Telemetry next;
                Open(next);
                return next.GetConsent();
            }

            const String kStateTemp = Format("{}{}", TelemetrySpool::kStateFileName, kAtomicTempSuffix);
            TestTempFolder _folder{"telemetry"};
            Path _save{_folder.PathOf("save")};
            TelemetryTestClock _clock;
        };

    }  // namespace

    TEST_F(TelemetrySpoolTest, TheConsentAndTheInstallIdPersist) {
        String install;
        {
            Telemetry telemetry;
            Open(telemetry);
            EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::NotAsked);
            telemetry.SetConsent(TelemetryConsent::Granted);
            install = telemetry.GetInstallId();
        }
        {
            Telemetry telemetry;
            Open(telemetry);
            EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::Granted);
            EXPECT_EQ(telemetry.GetInstallId(), StringView(install));
            telemetry.SetConsent(TelemetryConsent::Denied);
        }
        Telemetry telemetry;
        Open(telemetry);
        EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::Denied);
        EXPECT_EQ(telemetry.GetInstallId(), StringView(install)) << "a later request to delete needs the id";
        telemetry.SetConsent(TelemetryConsent::Granted);
        EXPECT_EQ(telemetry.GetInstallId(), StringView(install));
    }

    TEST_F(TelemetrySpoolTest, StoredPiecesAreSentOnceByTheNextRun) {
        Vector<String> sealed;
        String stream;
        {
            Telemetry telemetry;
            OpenGranted(telemetry, kSmallPieces);
            SendLevels(telemetry, 30);
            telemetry.Flush();
            for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
                sealed.push_back(piece.bytes);
            }
            stream = telemetry.GetStreamId();
            ASSERT_GE(sealed.size(), 3u);
            EXPECT_EQ(PieceFiles().size(), sealed.size()) << "stored at the seal";
        }
        {
            Telemetry telemetry;
            Open(telemetry, kSmallPieces);
            FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
            Deliver(telemetry);
            ASSERT_EQ(fake.delivered.size(), sealed.size());
            for (size_t i = 0; i < sealed.size(); ++i) {
                EXPECT_EQ(StringView(fake.delivered[i].stream), StringView(stream));
                EXPECT_EQ(fake.delivered[i].index, i);
                EXPECT_EQ(fake.delivered[i].bytes, sealed[i]);
            }
            EXPECT_TRUE(PieceFiles().empty());
        }
        Telemetry telemetry;
        Open(telemetry, kSmallPieces);
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());
    }

    TEST_F(TelemetrySpoolTest, RunsAreSentOldestFirst) {
        String first;
        int64_t started = 0;
        {
            Telemetry telemetry;
            OpenGranted(telemetry);
            SendLevels(telemetry, 1);
            telemetry.Close();
            first = telemetry.GetStreamId();
            started = telemetry.GetStartedUnixSeconds();
        }
        // Two runs that began in the same second are ordered by their random streams, so the later one gets a later name by hand
        const Vector<String> files = PieceFiles();
        ASSERT_EQ(files.size(), 1u);
        const String older = EarlierName(started, 60, StringView(files[0]).substr(StringView(files[0]).find('-')));
        ASSERT_TRUE(RenameFile(Channel(files[0]), Channel(older)).has_value());
        {
            Telemetry telemetry;
            Open(telemetry);
            SendLevels(telemetry, 1);
            telemetry.Close();
        }

        Telemetry telemetry;
        Open(telemetry);
        ASSERT_EQ(telemetry.GetSealedPieces().size(), 2u);
        EXPECT_EQ(StringView(telemetry.GetSealedPieces()[0].stream), StringView(first));
    }

    TEST_F(TelemetrySpoolTest, CloseStoresTheOpenPieceWithoutATransportAnswer) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        fake.answer = TelemetryPostResult::Pending;
        SendLevels(telemetry, 2);
        telemetry.Close();
        EXPECT_FALSE(telemetry.IsOpen());
        EXPECT_TRUE(fake.posts.empty());
        EXPECT_EQ(PieceFiles().size(), 1u);
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());

        SendLevels(telemetry, 1);
        telemetry.Flush();
        EXPECT_EQ(PieceFiles().size(), 1u) << "a closed channel records nothing";
    }

    TEST_F(TelemetrySpoolTest, NothingIsOnTheDiskBeforeTheConsent) {
        {
            Telemetry telemetry;
            Open(telemetry);
            SendLevels(telemetry, 5);
            telemetry.Flush();
        }
        EXPECT_FALSE(PathExists(Channel()));
    }

    TEST_F(TelemetrySpoolTest, ADenyRemovesTheStoredPieces) {
        Telemetry telemetry;
        OpenGranted(telemetry, kSmallPieces);
        SendLevels(telemetry, 30);
        ASSERT_FALSE(PieceFiles().empty());

        telemetry.SetConsent(TelemetryConsent::Denied);
        EXPECT_TRUE(PieceFiles().empty());
        EXPECT_EQ(Files().size(), 1u) << "the state stays";
    }

    TEST_F(TelemetrySpoolTest, TheCapHoldsOnTheDisk) {
        constexpr TelemetryLimits kLimits{.pieceBytes = 512, .storedBytes = 1200};
        Vector<String> kept;
        {
            Telemetry telemetry;
            OpenGranted(telemetry, kLimits);
            SendLevels(telemetry, 60);
            telemetry.Flush();
            for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
                kept.push_back(piece.bytes);
            }
        }
        size_t bytes = 0;
        for (const String& name : PieceFiles()) {
            bytes += ReadFile(Channel(name)).size();
        }
        EXPECT_LE(bytes, kLimits.storedBytes);
        EXPECT_EQ(PieceFiles().size(), kept.size());

        // A later run with a tighter cap drops the oldest of what it finds
        Telemetry telemetry;
        Open(telemetry, TelemetryLimits{.pieceBytes = 512, .storedBytes = 600});
        ASSERT_EQ(telemetry.GetSealedPieces().size(), 1u);
        EXPECT_EQ(telemetry.GetSealedPieces()[0].bytes, kept.back());
        EXPECT_GT(telemetry.GetDroppedCount(), 0u);
        EXPECT_EQ(PieceFiles().size(), 1u);
    }

    TEST_F(TelemetrySpoolTest, DamagedAndForeignFilesAreRemoved) {
        String good;
        int64_t started = 0;
        {
            Telemetry telemetry;
            OpenGranted(telemetry);
            SendLevels(telemetry, 3);
            telemetry.Close();
            started = telemetry.GetStartedUnixSeconds();
        }
        ASSERT_EQ(PieceFiles().size(), 1u);
        good = PieceFiles()[0];
        const String bytes = ReadFile(Channel(good));
        const String suffix(StringView(good).substr(StringView(good).find('-')));

        const Vector<String> damaged{
            "notes.txt",
            "state.json.tmp",
            EarlierName(started, 1, suffix),                                          // whole lines missing their last newline
            EarlierName(started, 2, suffix),                                          // too large for a piece
            EarlierName(started, 3, suffix),                                          // a start line and no event
            EarlierName(started, 4, suffix),                                          // a line that is no JSON
            EarlierName(started, 5, Format("-{}-{:010}.jsonl", String(32, '0'), 0)),  // another stream than its start line says
        };
        WriteFile(Channel(damaged[0]), "a file of somebody else");
        WriteFile(Channel(damaged[1]), "{}");
        WriteFile(Channel(damaged[2]), StringView(bytes).substr(0, bytes.size() - 1));
        WriteFile(Channel(damaged[3]), String(TelemetryLimits::kDefaultPieceBytes + 1, '\n'));
        WriteFile(Channel(damaged[4]), StringView(bytes).substr(0, bytes.find('\n') + 1));
        WriteFile(Channel(damaged[5]), Format("{}{{\n", bytes));
        WriteFile(Channel(damaged[6]), bytes);

        Telemetry telemetry;
        Open(telemetry);
        ASSERT_EQ(telemetry.GetSealedPieces().size(), 1u);
        EXPECT_EQ(telemetry.GetSealedPieces()[0].bytes, bytes);
        EXPECT_EQ(telemetry.GetSealedPieces()[0].events, 3u);
        EXPECT_EQ(PieceFiles(), Vector<String>{good});
    }

    TEST_F(TelemetrySpoolTest, ADamagedStateReadsAsNotAsked) {
        const String id(32, 'a');
        const Vector<String> states{
            "",
            "{",
            "[]",
            "{\"consent\":\"Maybe\"}",
            "{\"consent\":1}",
            "{\"consent\":\"Granted\"}",
            "{\"consent\":\"Granted\",\"install\":\"../../x\"}",
            "{\"consent\":\"Denied\",\"forget\":[\"../../x\"]}",
            Format("{{\"consent\":\"Granted\",\"install\":\"{}\",\"more\":1}}", id),
            Format("{{\"consent\":\"Granted\",\"install\":\"{}\"}}{}", id, String(TelemetrySpool::kMaxStateBytes, ' ')),
        };
        for (const String& state : states) {
            MakeEmptyDirectory(Channel());
            WriteFile(Channel(TelemetrySpool::kStateFileName), state);
            Telemetry telemetry;
            Open(telemetry);
            EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::NotAsked) << state.c_str();
            EXPECT_TRUE(telemetry.GetInstallId().empty()) << state.c_str();
            EXPECT_TRUE(Files().empty()) << state.c_str();
        }

        MakeEmptyDirectory(Channel());
        WriteFile(Channel(TelemetrySpool::kStateFileName), Format("{{\"consent\":\"Granted\",\"install\":\"{}\"}}", id));
        Telemetry telemetry;
        Open(telemetry);
        EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::Granted);
        EXPECT_EQ(telemetry.GetInstallId(), StringView(id));
    }

    TEST_F(TelemetrySpoolTest, ASuppressedChannelDoesNotTouchTheFolder) {
        {
            Telemetry telemetry;
            OpenGranted(telemetry);
            SendLevels(telemetry, 1);
            telemetry.Close();
        }
        WriteFile(Channel("notes.txt"), "left alone");
        const Vector<String> before = Files();
        ASSERT_EQ(before.size(), 3u) << "the state, a stored piece and the foreign file";
        const String state = ReadFile(Channel(TelemetrySpool::kStateFileName));

        Telemetry telemetry;
        telemetry.SetSuppressed(true);
        Open(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        telemetry.SetConsent(TelemetryConsent::Granted);
        SendLevels(telemetry, 1);
        telemetry.Flush();
        Deliver(telemetry);
        EXPECT_FALSE(telemetry.GetNextUpdate().has_value());
        telemetry.SetConsent(TelemetryConsent::Denied);
        telemetry.Close();

        EXPECT_TRUE(fake.posts.empty());
        EXPECT_EQ(Files(), before);
        EXPECT_EQ(ReadFile(Channel(TelemetrySpool::kStateFileName)), state);
    }

    TEST_F(TelemetrySpoolTest, EveryWriteAndRemovalIsToldToTheStorage) {
        int changes = 0;
        SetSaveChangedHandler([&changes] { ++changes; });

        Telemetry telemetry;
        Open(telemetry);
        telemetry.SetConsent(TelemetryConsent::Granted);
        EXPECT_EQ(changes, 1) << "the state";
        SendLevels(telemetry, 1);
        telemetry.Flush();
        EXPECT_EQ(changes, 2) << "a piece stored";
        SetFakeTransport(telemetry);
        Deliver(telemetry);
        EXPECT_EQ(changes, 3) << "a piece removed";

        SetSaveChangedHandler({});
    }

    TEST_F(TelemetrySpoolTest, AnAttachmentIsSentOnceByTheNextRunBetweenTheEventPieces) {
        {
            Telemetry telemetry;
            OpenGranted(telemetry);
            SendLevels(telemetry, 1);
            EXPECT_EQ(Attach(telemetry, kBlock), Optional<uint32_t>(1)) << "the open piece is sealed first";
            SendLevels(telemetry, 1);
            telemetry.Close();
        }
        {
            Telemetry telemetry;
            Open(telemetry);
            FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
            fake.answer = TelemetryPostResult::Retry;
            telemetry.Update(_clock.now);
            telemetry.Update(_clock.now);
            fake.answer = TelemetryPostResult::Sent;
            _clock.Advance(TelemetryLimits::kDefaultFirstRetryDelay);
            Deliver(telemetry);
            ASSERT_EQ(fake.delivered.size(), 3u);
            EXPECT_EQ(fake.delivered[0].kind, TelemetryPieceKind::Events);
            EXPECT_EQ(fake.delivered[1].kind, TelemetryPieceKind::Attachment);
            EXPECT_EQ(fake.delivered[2].kind, TelemetryPieceKind::Events);
            for (size_t i = 0; i < fake.delivered.size(); ++i) {
                EXPECT_EQ(fake.delivered[i].index, i);
            }
            EXPECT_EQ(StringView(fake.delivered[1].bytes), kBlock);
            EXPECT_TRUE(PieceFiles().empty());
        }
        Telemetry telemetry;
        Open(telemetry);
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());
    }

    TEST_F(TelemetrySpoolTest, ARetriedAttachmentPostsTheSameBytes) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        fake.answer = TelemetryPostResult::Retry;
        ASSERT_TRUE(Attach(telemetry, kBlock).has_value());
        telemetry.Update(_clock.now);
        telemetry.Update(_clock.now);
        fake.answer = TelemetryPostResult::Refused;
        _clock.Advance(TelemetryLimits::kDefaultFirstRetryDelay);
        Deliver(telemetry);
        ASSERT_EQ(fake.posts.size(), 2u);
        EXPECT_EQ(fake.posts[1].index, fake.posts[0].index);
        EXPECT_EQ(fake.posts[1].bytes, fake.posts[0].bytes);
        EXPECT_EQ(telemetry.GetDroppedCount(), 1u) << "a refused attachment is one lost";
        EXPECT_TRUE(PieceFiles().empty());
    }

    TEST_F(TelemetrySpoolTest, AttachmentsHaveCapsOfTheirOwn) {
        constexpr TelemetryLimits kLimits{.pieceBytes = 512, .storedBytes = 1200, .attachmentBytes = 100, .storedAttachmentBytes = 250};
        Telemetry telemetry;
        OpenGranted(telemetry, kLimits);
        SendLevels(telemetry, 1);
        EXPECT_FALSE(Attach(telemetry, {}).has_value());
        EXPECT_FALSE(Attach(telemetry, String(101, 'x')).has_value());
        EXPECT_EQ(telemetry.GetDroppedCount(), 2u);

        const Optional<uint32_t> first = Attach(telemetry, String(100, 'a'));
        const Optional<uint32_t> second = Attach(telemetry, String(100, 'b'));
        const Optional<uint32_t> third = Attach(telemetry, String(100, 'c'));
        ASSERT_TRUE(first && second && third);
        EXPECT_EQ(telemetry.GetDroppedCount(), 3u) << "the oldest attachment went";
        ASSERT_EQ(telemetry.GetSealedPieces().size(), 3u) << "and no event piece";
        EXPECT_EQ(telemetry.GetSealedPieces()[0].kind, TelemetryPieceKind::Events);
        EXPECT_EQ(telemetry.GetSealedPieces()[1].index, *second);
        EXPECT_EQ(PieceFiles().size(), 3u);

        // The attachment that is with the transport stays, the next oldest one goes
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        telemetry.Update(_clock.now);
        telemetry.Update(_clock.now);  // the event piece is delivered and the oldest attachment posted
        fake.answer = TelemetryPostResult::Pending;
        ASSERT_EQ(fake.posts.back().index, *second);
        ASSERT_TRUE(Attach(telemetry, String(100, 'd')).has_value());
        ASSERT_EQ(telemetry.GetSealedPieces().size(), 2u);
        EXPECT_EQ(telemetry.GetSealedPieces()[0].index, *second);
        EXPECT_NE(telemetry.GetSealedPieces()[1].index, *third);
    }

    TEST_F(TelemetrySpoolTest, NoAttachmentIsKeptWithoutConsent) {
        {
            Telemetry telemetry;
            Open(telemetry);
            EXPECT_FALSE(Attach(telemetry, kBlock).has_value());
            EXPECT_TRUE(telemetry.GetSealedPieces().empty());
            EXPECT_EQ(telemetry.GetDroppedCount(), 0u);
        }
        EXPECT_FALSE(PathExists(Channel()));

        Telemetry telemetry;
        OpenGranted(telemetry);
        ASSERT_TRUE(Attach(telemetry, kBlock).has_value());
        ASSERT_EQ(PieceFiles().size(), 1u);
        telemetry.SetConsent(TelemetryConsent::Denied);
        EXPECT_TRUE(PieceFiles().empty());
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());
    }

    TEST_F(TelemetrySpoolTest, AnEmptyOrOversizedAttachmentFileIsRemoved) {
        int64_t started = 0;
        {
            Telemetry telemetry;
            OpenGranted(telemetry);
            ASSERT_TRUE(Attach(telemetry, kBlock).has_value());
            started = telemetry.GetStartedUnixSeconds();
        }
        ASSERT_EQ(PieceFiles().size(), 1u);
        const String good = PieceFiles()[0];
        EXPECT_TRUE(StringView(good).ends_with(TelemetrySpool::kAttachmentExtension));
        const String suffix(StringView(good).substr(StringView(good).find('-')));
        WriteFile(Channel(EarlierName(started, 1, suffix)), "");
        WriteFile(Channel(EarlierName(started, 2, suffix)), String(kBlock.size() + 1, 'x'));

        Telemetry telemetry;
        Open(telemetry, TelemetryLimits{.attachmentBytes = kBlock.size()});
        ASSERT_EQ(telemetry.GetSealedPieces().size(), 1u);
        EXPECT_EQ(StringView(telemetry.GetSealedPieces()[0].bytes), kBlock);
        EXPECT_EQ(PieceFiles(), Vector<String>{good});
    }

    TEST_F(TelemetrySpoolTest, AWithdrawnConsentDoesNotSurviveAStateThatCannotBeWritten) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        SendLevels(telemetry, 1);
        telemetry.Flush();
        BlockStateWrites();

        telemetry.SetConsent(TelemetryConsent::Denied);
        EXPECT_EQ(Files(), Vector<String>{kStateTemp}) << "neither the grant nor a piece is left";
        EXPECT_EQ(NextRunConsent(), TelemetryConsent::NotAsked);
    }

    TEST_F(TelemetrySpoolTest, UpdateWritesAStateThatWasNotStoredOnceItIsDue) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        BlockStateWrites();
        telemetry.SetConsent(TelemetryConsent::Denied);
        const Telemetry::Clock::time_point first = Require(telemetry.GetNextUpdate());

        _clock.now = first;
        telemetry.Update(_clock.now);
        const Telemetry::Clock::time_point second = Require(telemetry.GetNextUpdate());
        EXPECT_GT(second, first) << "a write that fails again is not due at once";

        UnblockStateWrites();
        telemetry.Update(_clock.now);
        EXPECT_FALSE(PathExists(Channel(TelemetrySpool::kStateFileName))) << "not before it is due";
        _clock.now = second;
        telemetry.Update(_clock.now);
        EXPECT_FALSE(telemetry.GetNextUpdate().has_value());
        EXPECT_EQ(NextRunConsent(), TelemetryConsent::Denied);
    }

    TEST_F(TelemetrySpoolTest, CloseAndTheBackgroundDoNotWaitForTheStateRetry) {
        for (const bool background : {false, true}) {
            Telemetry telemetry;
            OpenGranted(telemetry);
            BlockStateWrites();
            telemetry.SetConsent(TelemetryConsent::Denied);
            UnblockStateWrites();

            if (background) {
                telemetry.EnterBackground();
            } else {
                telemetry.Close();
            }
            EXPECT_EQ(NextRunConsent(), TelemetryConsent::Denied) << background;
        }
    }

    TEST_F(TelemetrySpoolTest, ADeletionRequestOutlivesAStateThatCouldNotBeWritten) {
        String install;
        {
            Telemetry telemetry;
            OpenGranted(telemetry);
            install = telemetry.GetInstallId();
            BlockStateWrites();
            telemetry.RequestDeletion();
            UnblockStateWrites();
            telemetry.Close();
        }
        Telemetry telemetry;
        Open(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        Deliver(telemetry);
        ASSERT_EQ(fake.delivered.size(), 1u);
        EXPECT_EQ(fake.delivered[0].kind, TelemetryPieceKind::Forget);
        EXPECT_NE(StringView(fake.delivered[0].bytes).find(StringView(install)), StringView::npos);
    }

    TEST_F(TelemetrySpoolTest, AStoredDenyStaysWhenAWriteFails) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        telemetry.SetConsent(TelemetryConsent::Denied);
        const String stored = ReadFile(Channel(TelemetrySpool::kStateFileName));
        BlockStateWrites();

        telemetry.RequestDeletion();
        EXPECT_EQ(ReadFile(Channel(TelemetrySpool::kStateFileName)), stored);
    }

}  // namespace BECore::Tests
