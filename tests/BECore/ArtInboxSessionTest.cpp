#include <BECore/File/File.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Inbox/ArtInboxControl.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// What the fake acceptors were called with (a function pointer cannot capture)
        struct Written {
            String kind;
            String name;
            String path;
            int32_t padding = -1;
            String atlas;
        };
        Vector<Written> gWritten;

        std::expected<ArtGenAcceptAnswer, ControlError> WriteImage(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& plan, SceneNode* /*node*/) {
            gWritten.push_back({"image", String(sprite), variant.path, plan.settings.padding, plan.atlas});
            ArtGenAcceptAnswer answer;
            answer.sprite = String(sprite);
            return answer;
        }

        std::expected<ArtGenAcceptAnswer, ControlError> WriteSound(const ArtGenVariant& variant, const ArtGenSoundTarget& target, const ArtGenSoundSettings& /*settings*/, SceneNode* /*node*/) {
            gWritten.push_back({"audio", target.name, variant.path});
            return ArtGenAcceptAnswer{};
        }

        std::expected<ArtGenAcceptAnswer, ControlError> WriteModel(const ArtGenVariant& variant, StringView name, SceneNode* /*node*/) {
            gWritten.push_back({"model", String(name), variant.path});
            return ArtGenAcceptAnswer{};
        }

        class ArtInboxSessionTest : public ::testing::Test {
        protected:
            void SetUp() override {
                gWritten.clear();
                _session.SetAcceptor(&WriteImage);
                _session.SetSoundAcceptor(&WriteSound);
                _session.SetModelAcceptor(&WriteModel);
            }

            void Open() {
                _session.SetAppRoot(_folder.Root().View());
            }

            void Put(StringView file, StringView record) {
                const Path path = _folder.Root() / kArtGenOutFolder / file;
                ASSERT_TRUE(WriteFileAtomically(path.View(), StringView("bytes")).has_value());
                const String stem(file.substr(0, file.rfind('.')));
                ASSERT_TRUE(WriteFileAtomically((_folder.Root() / kArtGenOutFolder / Format("{}.artgen.json", stem)).View(), record).has_value());
            }

            ArtInboxAnswer Inbox(StringView params) {
                auto answer = _session.HandleInbox(JsonDoc(params));
                EXPECT_TRUE(answer.has_value()) << (answer ? "" : answer.error().message.c_str());
                return answer ? std::move(*answer) : ArtInboxAnswer{};
            }

            String InboxError(StringView params) {
                const auto answer = _session.HandleInbox(JsonDoc(params));
                return answer ? String() : answer.error().code;
            }

            std::expected<ArtGenAcceptAnswer, ControlError> Accept(StringView order, StringView rest) {
                return _session.HandleAccept(JsonDoc(StringView(Format(R"({{"order":"{}",{}}})", order, rest))));
            }

            /// The id of the order of @p subject
            String IdOf(StringView subject) {
                const ArtInboxAnswer answer = Inbox("{}");
                for (const ArtInboxRowAnswer& row : Require(answer.orders)) {
                    if (StringView(row.subject) == subject) {
                        return row.id;
                    }
                }
                ADD_FAILURE() << "no order of " << String(subject).c_str();
                return {};
            }

            TestTempFolder _folder{"art_inbox_session"};
            ArtGenSession _session;
        };

    }  // namespace

    TEST_F(ArtInboxSessionTest, TheMethodListsChoosesAndRejectsWithoutMarkingSeen) {
        Put("x/a.png", R"({"seed":1,"subject":"pawn","preset":"wood"})");
        Put("x/b.png", R"({"seed":2,"subject":"pawn","preset":"wood"})");
        Open();
        const String id = IdOf("pawn");

        const ArtInboxAnswer chosen = Inbox(StringView(Format(R"({{"order":"{}","seed":2,"choice":"chosen"}})", id)));
        EXPECT_EQ(Require(chosen.order).chosen, Optional<int64_t>(2));
        EXPECT_FALSE(Require(chosen.order).seen);
        const ArtInboxAnswer rejected = Inbox(StringView(Format(R"({{"order":"{}","choice":"rejected"}})", id)));
        EXPECT_EQ(Require(rejected.order).chosen, Optional<int64_t>());
        EXPECT_TRUE(At(Require(rejected.variants), 1).rejected);

        // `seen` is of the variants there were: a later one makes the order new
        ASSERT_TRUE(_session.GetInbox().MarkSeen(StringView(id)).has_value());
        EXPECT_TRUE(Require(Inbox(StringView(Format(R"({{"order":"{}"}})", id))).order).seen);
        Put("x/c.png", R"({"seed":3,"subject":"pawn","preset":"wood"})");
        _session.GetInbox().Rescan();
        EXPECT_FALSE(Require(Inbox(StringView(Format(R"({{"order":"{}"}})", id))).order).seen);

        EXPECT_EQ(InboxError(R"({"order":"nobody#0"})"), kArtInboxNoOrderCode);
        EXPECT_EQ(InboxError(StringView(Format(R"({{"order":"{}","seed":9,"choice":"chosen"}})", id))), "artgen_no_variant");
        EXPECT_EQ(InboxError(R"({"seed":1})"), "invalid_params");
    }

    TEST_F(ArtInboxSessionTest, AcceptTakesTheRecordsSettingsAndSaysWhoseTheOrderWas) {
        Put("x/a.png", R"({"seed":1,"subject":"pawn","preset":"wood","app":"elsewhere","presetData":{"accept":{"padding":7},"atlas":"pieces"}})");
        Put("x/knock.flac", R"({"seed":2,"subject":"knock","preset":"wood"})");
        Put("x/king.glb", R"({"seed":3,"subject":"king","preset":"wood"})");
        Open();
        const String pawn = IdOf("pawn");

        const auto image = Accept(StringView(pawn), R"("seed":1,"sprite":"pawn")");
        ASSERT_TRUE(image.has_value());
        EXPECT_EQ(image->madeFor, Optional<String>("elsewhere"));
        ASSERT_EQ(gWritten.size(), 1u);
        EXPECT_EQ(gWritten.back().padding, 7);
        EXPECT_EQ(gWritten.back().atlas, "pieces");
        const ArtInboxRowAnswer row = Require(Inbox(StringView(Format(R"({{"order":"{}"}})", pawn))).order);
        EXPECT_EQ(row.accepted, Optional<String>("pawn"));
        EXPECT_EQ(row.chosen, Optional<int64_t>(1));

        ASSERT_TRUE(Accept(StringView(IdOf("knock")), R"("seed":2,"name":"knock")").has_value());
        EXPECT_EQ(gWritten.back().kind, "audio");
        ASSERT_TRUE(Accept(StringView(IdOf("king")), R"("seed":3,"name":"king")").has_value());
        EXPECT_EQ(gWritten.back().kind, "model");

        const auto missing = Accept(StringView(pawn), R"("seed":9,"sprite":"pawn")");
        ASSERT_FALSE(missing.has_value());
        EXPECT_EQ(missing.error().code, "artgen_no_variant");
    }

    TEST_F(ArtInboxSessionTest, ARowOfASetKeepsItsManifestAtAcceptAndIsPickedByAChoice) {
        ArtGenSet set;
        set.name = "pieces";
        set.created = "2026-11-17T10:00:00Z";
        set.preset = "wood";
        ArtGenSetJob job;
        job.name = "knight";
        job.subject = "knight";
        job.state = ArtGenSetJobState::Done;
        for (const int64_t seed : {100, 101}) {
            job.variants.push_back({seed, Format("knight/knight_{}.png", seed), Format("knight/knight_{}.artgen.json", seed), "image"});
        }
        job.pick = 100;
        set.jobs.push_back(std::move(job));
        ASSERT_TRUE(WriteManifest(_folder.Root(), set).has_value());
        Put("pieces/knight/knight_100.png", R"({"seed":100,"subject":"knight","preset":"wood"})");
        Put("pieces/knight/knight_101.png", R"({"seed":101,"subject":"knight","preset":"wood"})");
        Open();
        const String id = IdOf("knight");

        ASSERT_TRUE(Accept(StringView(id), R"("seed":101,"sprite":"horse")").has_value());
        EXPECT_EQ(Require(_session.FindSet("pieces")).jobs.front().pick, Optional<int64_t>(100));
        EXPECT_EQ(Require(Inbox(StringView(Format(R"({{"order":"{}"}})", id))).order).chosen, Optional<int64_t>(101));
        EXPECT_FALSE(Accept(StringView(id), R"("seed":101,"sprite":"horse","atlas":"x")").has_value());

        // A pick of another seed than the accepted one is the chosen one, too
        const ArtInboxAnswer other = Inbox(StringView(Format(R"({{"order":"{}","seed":100,"choice":"chosen"}})", id)));
        EXPECT_EQ(Require(_session.FindSet("pieces")).jobs.front().pick, Optional<int64_t>(100));
        EXPECT_EQ(Require(other.order).chosen, Optional<int64_t>(100));

        const ArtInboxAnswer picked = Inbox(StringView(Format(R"({{"order":"{}","seed":101,"choice":"chosen"}})", id)));
        EXPECT_EQ(Require(_session.FindSet("pieces")).jobs.front().pick, Optional<int64_t>(101));
        EXPECT_EQ(Require(picked.order).chosen, Optional<int64_t>(101));
    }

    TEST_F(ArtInboxSessionTest, APickOfASetRowIsListedAtOnce) {
        ArtGenSet set;
        set.name = "pieces";
        set.created = "2026-11-17T10:00:00Z";
        set.preset = "wood";
        ArtGenSetJob job;
        job.name = "knight";
        job.subject = "knight";
        job.state = ArtGenSetJobState::Done;
        for (const int64_t seed : {100, 101}) {
            job.variants.push_back({seed, Format("knight/knight_{}.png", seed), Format("knight/knight_{}.artgen.json", seed), "image"});
        }
        job.pick = 100;
        set.jobs.push_back(std::move(job));
        ASSERT_TRUE(WriteManifest(_folder.Root(), set).has_value());
        Put("pieces/knight/knight_100.png", R"({"seed":100,"subject":"knight","preset":"wood"})");
        Put("pieces/knight/knight_101.png", R"({"seed":101,"subject":"knight","preset":"wood"})");
        Open();
        const String id = IdOf("knight");

        ASSERT_TRUE(_session.HandlePick(JsonDoc(R"({"set":"pieces","job":"knight","seed":101})")).has_value());

        EXPECT_EQ(Require(Inbox(StringView(Format(R"({{"order":"{}"}})", id))).order).chosen, Optional<int64_t>(101));
    }

    TEST_F(ArtInboxSessionTest, WhatARunLeftIsThereWhenItHasEnded) {
        Open();
        ASSERT_TRUE(_session.HandlePoll(JsonDoc(R"({"state":"ready","presets":[{"name":"wood"}]})")).has_value());
        const auto id = _session.Request("wood", "pawn", 1, 5);
        ASSERT_TRUE(id.has_value());
        ASSERT_TRUE(_session.HandlePoll(JsonDoc(R"({"state":"ready","presets":[{"name":"wood"}]})")).has_value());
        EXPECT_TRUE(_session.GetInbox().Orders().empty());

        Put("service/pawn_5.png", R"({"seed":5,"subject":"pawn","preset":"wood"})");
        // Nothing is read while the run is in work
        EXPECT_TRUE(_session.GetInbox().Orders().empty());
        ASSERT_TRUE(_session.HandleDone(JsonDoc(StringView(Format(R"({{"id":{},"status":"ok"}})", *id)))).has_value());

        EXPECT_EQ(_session.GetInbox().Orders().size(), 1u);
    }

}  // namespace BECore::Tests
