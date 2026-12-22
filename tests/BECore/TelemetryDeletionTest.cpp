#include <BECore/File/File.h>
#include <BECore/Format/Format.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/TelemetryTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

// What a person can ask for and what goes by itself: the deletion request and the age limit of what is kept

namespace BECore::Tests {
    namespace {

        String RequestFor(StringView install) {
            return Format("{{\"install\":\"{}\"}}\n", install);
        }

        class TelemetryDeletionTest : public ::testing::Test {
        protected:
            void Open(Telemetry& telemetry, const TelemetryLimits& limits = {}) {
                telemetry.Open(MakeTelemetryOptions(_clock, limits, _save));
            }

            /// Granted, with one stored event piece; returns the install id
            String OpenGrantedWithAPiece(Telemetry& telemetry) {
                Open(telemetry);
                telemetry.SetConsent(TelemetryConsent::Granted);
                telemetry.Send(TelemetryTestLevel{.level = 1});
                telemetry.Flush();
                return String(telemetry.GetInstallId());
            }

            /// Updates long enough for every back-off to pass
            void Pump(Telemetry& telemetry) {
                constexpr int kEnough = 40;
                for (int i = 0; i < kEnough; ++i) {
                    telemetry.Update(_clock.now);
                    _clock.Advance(TelemetryLimits::kDefaultMaxRetryDelay);
                }
            }

            Vector<String> Files() const {
                Vector<String> names;
                EXPECT_TRUE(WalkDirectory(_save / TelemetrySpool::kFolderName, WalkMode::Folder, [&names](StringView name, FileKind) {
                                if (name != TelemetrySpool::kStateFileName) {
                                    names.emplace_back(name.data(), name.size());
                                }
                                return true;
                            }).has_value());
                return names;
            }

            TestTempFolder _folder{"telemetry_deletion"};
            Path _save{_folder.PathOf("save")};
            TelemetryTestClock _clock;
        };

    }  // namespace

    TEST_F(TelemetryDeletionTest, ARequestAfterANoOutlivesTheRunAndIsPostedOnce) {
        String install;
        {
            Telemetry telemetry;
            install = OpenGrantedWithAPiece(telemetry);
            telemetry.SetConsent(TelemetryConsent::Denied);
            ASSERT_TRUE(telemetry.CanRequestDeletion()) << "a no keeps the id";
            telemetry.RequestDeletion();
            EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::Denied);
            EXPECT_TRUE(telemetry.GetInstallId().empty());
            EXPECT_FALSE(telemetry.CanRequestDeletion());

            FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
            fake.answer = TelemetryPostResult::Retry;
            EXPECT_TRUE(telemetry.GetNextUpdate().has_value()) << "due without consent";
            Pump(telemetry);
            EXPECT_FALSE(fake.posts.empty());
            EXPECT_TRUE(fake.delivered.empty());
        }
        {
            Telemetry telemetry;
            Open(telemetry);
            EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::Denied);
            FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
            Pump(telemetry);
            ASSERT_EQ(fake.posts.size(), 1u);
            EXPECT_EQ(fake.posts[0].kind, TelemetryPieceKind::Forget);
            EXPECT_EQ(StringView(fake.posts[0].stream), telemetry.GetStreamId());
            EXPECT_EQ(StringView(fake.posts[0].bytes), StringView(RequestFor(install)));
            EXPECT_FALSE(telemetry.GetNextUpdate().has_value());
        }
        Telemetry telemetry;
        Open(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        Pump(telemetry);
        EXPECT_TRUE(fake.posts.empty());
    }

    TEST_F(TelemetryDeletionTest, ARefusedRequestWaitsAndGoesBeforeWhatANewGrantRecords) {
        Telemetry telemetry;
        const String old = OpenGrantedWithAPiece(telemetry);
        telemetry.RequestDeletion();
        EXPECT_TRUE(Files().empty()) << "what was queued is dropped";

        telemetry.SetConsent(TelemetryConsent::Granted);
        const String renewed(telemetry.GetInstallId());
        EXPECT_NE(StringView(renewed), StringView(old));
        telemetry.Send(TelemetryTestLevel{.level = 2});  // still open when the request takes its index

        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        fake.answer = TelemetryPostResult::Refused;
        Pump(telemetry);
        ASSERT_GT(fake.posts.size(), 1u);
        for (const FakeTelemetryTransport::Post& post : fake.posts) {
            EXPECT_EQ(post.kind, TelemetryPieceKind::Forget);
            EXPECT_EQ(post.index, fake.posts[0].index);
            EXPECT_EQ(post.bytes, fake.posts[0].bytes);
        }
        EXPECT_EQ(telemetry.GetDroppedCount(), 0u);

        fake.answer = TelemetryPostResult::Sent;
        Pump(telemetry);
        ASSERT_EQ(fake.delivered.size(), 2u);
        EXPECT_EQ(StringView(fake.delivered[0].bytes), StringView(RequestFor(old)));
        EXPECT_EQ(fake.delivered[1].kind, TelemetryPieceKind::Events);
        EXPECT_NE(fake.delivered[1].index, fake.delivered[0].index);
        EXPECT_NE(StringView(fake.delivered[1].bytes).find(Format("\"index\":{},\"install\":\"{}\"", fake.delivered[1].index, renewed)), StringView::npos) << fake.delivered[1].bytes.c_str();
    }

    TEST_F(TelemetryDeletionTest, WithoutConsentNothingElseLeaves) {
        Telemetry telemetry;
        Open(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        EXPECT_FALSE(telemetry.CanRequestDeletion()) << "no id before the first grant";
        telemetry.RequestDeletion();
        EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::NotAsked);

        for (const TelemetryConsent consent : {TelemetryConsent::NotAsked, TelemetryConsent::Denied}) {
            if (consent == TelemetryConsent::Denied) {
                telemetry.SetConsent(TelemetryConsent::Granted);
                telemetry.Send(TelemetryTestLevel{});
                telemetry.SetConsent(consent);
            }
            telemetry.Send(TelemetryTestLevel{});
            telemetry.EnterBackground();
            Pump(telemetry);
            EXPECT_TRUE(fake.posts.empty());
            EXPECT_FALSE(telemetry.GetNextUpdate().has_value());
        }
    }

    TEST_F(TelemetryDeletionTest, ARequestWaitsForThePostUnderWay) {
        for (const bool deniedFirst : {false, true}) {
            SCOPED_TRACE(deniedFirst);
            Telemetry telemetry;
            OpenGrantedWithAPiece(telemetry);
            FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
            fake.answer = TelemetryPostResult::Pending;
            telemetry.Update(_clock.now);
            ASSERT_EQ(fake.posts.size(), 1u);

            if (deniedFirst) {
                telemetry.SetConsent(TelemetryConsent::Denied);
            }
            telemetry.RequestDeletion();
            Pump(telemetry);
            EXPECT_EQ(fake.posts.size(), 1u) << "nothing overtakes the piece that is still being posted";

            fake.answer = TelemetryPostResult::Retry;
            telemetry.Update(_clock.now);
            ASSERT_EQ(fake.posts.size(), 2u) << "no back-off for the answer of a withdrawn piece";
            EXPECT_EQ(fake.posts[1].kind, TelemetryPieceKind::Forget);

            fake.answer = TelemetryPostResult::Sent;
            Pump(telemetry);
            EXPECT_EQ(fake.posts.size(), 2u);
            EXPECT_FALSE(telemetry.GetNextUpdate().has_value());
        }
    }

    TEST_F(TelemetryDeletionTest, TheAnswerOfAWithdrawnPieceTouchesNoLaterOne) {
        Telemetry telemetry;
        OpenGrantedWithAPiece(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        fake.answer = TelemetryPostResult::Pending;
        telemetry.Update(_clock.now);
        telemetry.SetConsent(TelemetryConsent::Denied);
        telemetry.SetConsent(TelemetryConsent::Granted);
        telemetry.Send(TelemetryTestLevel{.level = 2});
        telemetry.Flush();

        fake.answer = TelemetryPostResult::Sent;
        telemetry.Update(_clock.now);
        ASSERT_EQ(fake.posts.size(), 2u);
        EXPECT_NE(fake.posts[1].index, fake.posts[0].index);
        EXPECT_EQ(telemetry.GetSealedPieces().size(), 1u) << "the new piece waits for its own answer";
    }

    TEST_F(TelemetryDeletionTest, ARequestForgottenWhileBeingPostedTakesNoOtherWithIt) {
        Telemetry telemetry;
        Open(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        fake.answer = TelemetryPostResult::Pending;
        Vector<String> installs;
        for (size_t i = 0; i <= kMaxTelemetryDeletions; ++i) {
            telemetry.SetConsent(TelemetryConsent::Granted);
            installs.emplace_back(telemetry.GetInstallId());
            telemetry.RequestDeletion();
            telemetry.Update(_clock.now);  // the first one stays with the transport
        }

        fake.answer = TelemetryPostResult::Sent;
        Pump(telemetry);
        ASSERT_EQ(fake.posts.size(), kMaxTelemetryDeletions + 1);
        EXPECT_EQ(StringView(fake.posts[1].bytes), StringView(RequestFor(installs[1])));
    }

    TEST_F(TelemetryDeletionTest, ASuppressedRunPostsNoRequest) {
        {
            Telemetry telemetry;
            OpenGrantedWithAPiece(telemetry);
            telemetry.RequestDeletion();
        }
        {
            Telemetry telemetry;
            telemetry.SetSuppressed(true);
            Open(telemetry);
            FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
            EXPECT_FALSE(telemetry.CanRequestDeletion());
            Pump(telemetry);
            EXPECT_TRUE(fake.posts.empty());
            EXPECT_FALSE(telemetry.GetNextUpdate().has_value());
        }
        Telemetry telemetry;
        Open(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        Pump(telemetry);
        EXPECT_EQ(fake.delivered.size(), 1u);
    }

    TEST_F(TelemetryDeletionTest, OverTheBoundTheOldestRequestIsForgotten) {
        Vector<String> installs;
        {
            Telemetry telemetry;
            Open(telemetry);
            for (size_t i = 0; i <= kMaxTelemetryDeletions; ++i) {
                telemetry.SetConsent(TelemetryConsent::Granted);
                installs.emplace_back(telemetry.GetInstallId());
                telemetry.RequestDeletion();
            }
        }
        Telemetry telemetry;
        Open(telemetry);
        FakeTelemetryTransport& fake = SetFakeTransport(telemetry);
        Pump(telemetry);
        ASSERT_EQ(fake.delivered.size(), kMaxTelemetryDeletions);
        for (size_t i = 0; i < fake.delivered.size(); ++i) {
            EXPECT_EQ(StringView(fake.delivered[i].bytes), StringView(RequestFor(installs[i + 1])));
        }
    }

    TEST_F(TelemetryDeletionTest, WhatIsOlderThanTheRetentionIsRemovedAtOpen) {
        int64_t now = 0;
        {
            Telemetry telemetry;
            OpenGrantedWithAPiece(telemetry);
            constexpr uint8_t kByte = 7;
            ASSERT_TRUE(telemetry.Attach({&kByte, 1}).has_value());
            now = telemetry.GetStartedUnixSeconds();
        }
        // The age is in the file's name, so an old run is this one renamed
        const Path channel = _save / TelemetrySpool::kFolderName;
        const auto startedAgo = [now](std::chrono::days age, StringView name) { return Format("{:012}{}", now - std::chrono::seconds(age).count(), name.substr(name.find('-'))); };
        constexpr std::chrono::days kDay{1};
        const Vector<String> files = Files();
        ASSERT_EQ(files.size(), 2u);
        for (const String& name : files) {
            const Path path = channel / StringView(name);
            WriteFile(channel / StringView(startedAgo(kTelemetryRetentionDays - kDay, name)), ReadFile(path));
            ASSERT_TRUE(RenameFile(path, channel / StringView(startedAgo(kTelemetryRetentionDays + kDay, name))).has_value());
        }
        const String report = startedAgo(kTelemetryRetentionDays + kDay, Format("-{}-{:010}.crash", String(32, 'a'), 0));
        WriteFile(channel / StringView(report), "kind: signal\nreason: SIGSEGV\n");

        Telemetry telemetry;
        Open(telemetry);
        EXPECT_EQ(telemetry.GetSealedPieces().size(), 2u) << "the run inside the retention, and no record of the old crash";
        EXPECT_EQ(Files().size(), 2u);
    }

}  // namespace BECore::Tests
