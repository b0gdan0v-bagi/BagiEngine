#include <BECore/Utils/StringUtils.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const String kDigest(64, 'a');

        String FileRow(uint32_t n, StringView name, uint64_t size = 10, StringView digest = kDigest, StringView more = {}) {
            return Format(R"({{"n": {}, "artifact": "art", "name": "{}", "size": {}, "sha256": "{}"{}}})", n, name, size, digest, more);
        }

        String DoneOrder(StringView files) {
            return Format(R"({{"id": "o1", "state": "done", "files": [{}]}})", files);
        }

        ArtGenGpuOrder ReadOrder(StringView text) {
            return Require(ReadArtGenGpuOrder(text));
        }

    }  // namespace

    TEST(ArtGenGpuWireTest, AStatusNamesTheMachineAndItsPresets) {
        const auto status = Require(ReadArtGenGpuStatus(R"({"machine": {"state": "busy", "note": " one run\nbefore you ", "more": 1}, "presets": ["icon", 5, "", "coin"], "extra": {}})"));
        EXPECT_EQ(status.machine, ArtGenGpuMachine::Busy);
        EXPECT_EQ(status.note, "one run before you");
        ASSERT_EQ(status.presets.size(), 2u);
        EXPECT_EQ(status.presets[0], "icon");
        EXPECT_EQ(status.presets[1], "coin");
    }

    TEST(ArtGenGpuWireTest, AMachineStateOfANewerServerForbidsNothing) {
        EXPECT_EQ(Require(ReadArtGenGpuStatus(R"({"machine": {"state": "warming"}})")).machine, ArtGenGpuMachine::Unknown);
        EXPECT_EQ(Require(ReadArtGenGpuStatus(R"({"machine": {"state": "offline"}})")).machine, ArtGenGpuMachine::Offline);
        EXPECT_EQ(Require(ReadArtGenGpuStatus(R"({"machine": {"state": "online"}})")).machine, ArtGenGpuMachine::Online);
        EXPECT_FALSE(ReadArtGenGpuStatus(R"({"presets": []})").has_value());
    }

    TEST(ArtGenGpuWireTest, TheAnswerToANewOrderIsAnIdFitForAPath) {
        EXPECT_EQ(Require(ReadArtGenGpuOrderId(R"({"id": "run_12-a"})")), "run_12-a");
        for (const StringView body : {R"({})", R"({"id": 12})", R"({"id": ""})", R"({"id": "../x"})", R"({"id": "a/b"})", R"({"id": "a?b"})", R"(["id"])"}) {
            EXPECT_FALSE(ReadArtGenGpuOrderId(body).has_value()) << String(body).c_str();
        }
        EXPECT_FALSE(ReadArtGenGpuOrderId(Format(R"({{"id": "{}"}})", String(kMaxArtGenGpuIdBytes + 1, 'a'))).has_value());
    }

    TEST(ArtGenGpuWireTest, TheListHoldsTheOrdersThatCanBeAskedFor) {
        const auto rows = Require(ReadArtGenGpuOrders(R"({"orders": [{"id": "a", "key": "k1", "app": "chess", "state": "running"}, {"key": "lost"}, {"id": "b/c"}, {"id": "d", "state": "paused"}]})"));
        ASSERT_EQ(rows.size(), 2u);
        EXPECT_EQ(rows[0].id, "a");
        EXPECT_EQ(rows[0].key, "k1");
        EXPECT_EQ(rows[0].app, "chess");
        EXPECT_EQ(rows[0].state, ArtGenGpuOrderState::Running);
        EXPECT_EQ(rows[1].state, ArtGenGpuOrderState::Queued);
        EXPECT_FALSE(ReadArtGenGpuOrders(R"({"orders": {}})").has_value());
    }

    TEST(ArtGenGpuWireTest, TheListIsCutAtItsCap) {
        String rows;
        for (size_t i = 0; i <= kMaxArtGenGpuOrders; ++i) {
            rows += Format(R"({}{{"id": "o{}"}})", i == 0 ? "" : ",", i);
        }
        EXPECT_EQ(Require(ReadArtGenGpuOrders(Format(R"({{"orders": [{}]}})", rows))).size(), kMaxArtGenGpuOrders);
    }

    TEST(ArtGenGpuWireTest, AWaitingOrderSaysWhereItStands) {
        const ArtGenGpuOrder order = ReadOrder(R"({"id": "o1", "state": "running", "ahead": 2, "percent": 140, "note": "sampling", "new": true})");
        EXPECT_EQ(order.state, ArtGenGpuOrderState::Running);
        EXPECT_EQ(Require(order.ahead), 2);
        EXPECT_EQ(Require(order.percent), 100);
        EXPECT_EQ(order.note, "sampling");
        EXPECT_TRUE(order.files.empty());

        const ArtGenGpuOrder bare = ReadOrder(R"({"id": "o1", "ahead": -1, "percent": "half"})");
        EXPECT_EQ(bare.state, ArtGenGpuOrderState::Queued);
        EXPECT_FALSE(bare.ahead.has_value());
        EXPECT_FALSE(bare.percent.has_value());
    }

    TEST(ArtGenGpuWireTest, AStateOfANewerServerIsStillWaiting) {
        EXPECT_EQ(ReadOrder(R"({"id": "o1", "state": "uploading"})").state, ArtGenGpuOrderState::Queued);
        EXPECT_EQ(ReadOrder(R"({"id": "o1", "state": "failed"})").state, ArtGenGpuOrderState::Failed);
        EXPECT_EQ(ReadOrder(R"({"id": "o1", "state": "canceled"})").state, ArtGenGpuOrderState::Canceled);
        EXPECT_EQ(ReadOrder(R"({"id": "o1", "state": "done"})").state, ArtGenGpuOrderState::Done);
    }

    TEST(ArtGenGpuWireTest, AFinishedOrderListsItsFiles) {
        const String upper(64, 'A');
        const ArtGenGpuOrder order = ReadOrder(DoneOrder(FileRow(0, "coin_7.png", 123, upper, R"(, "provenance": {"seed": 7, "model": "sdxl"}, "unknown": 1)")));
        ASSERT_EQ(order.files.size(), 1u);
        const ArtGenGpuFile& file = order.files[0];
        EXPECT_EQ(file.n, 0u);
        EXPECT_EQ(file.artifact, "art");
        EXPECT_EQ(file.name, "coin_7.png");
        EXPECT_EQ(file.size, 123u);
        EXPECT_EQ(file.sha256, kDigest);
        EXPECT_EQ(file.provenance, R"({"model":"sdxl","seed":7})");
        EXPECT_EQ(order.refusedFiles, 0u);
    }

    TEST(ArtGenGpuWireTest, AFileNameThatCouldLeaveTheFolderIsRefused) {
        for (const StringView name : {"",       ".",      "..",     "../a.png", "a/../b.png", "a/b.png",  "/etc/passwd", "C:\\\\a.png", "C:a.png",    "a\\\\b.png", "a..png", ".hidden.png",
                                      " a.png", "a.png ", "a.png.", "con.png",  "NUL",        "Com1.glb", "lpt9 .png",   "a\\tb.png",   "\\u00e9.png"}) {
            const ArtGenGpuOrder order = ReadOrder(DoneOrder(FileRow(0, name)));
            EXPECT_TRUE(order.files.empty()) << String(name).c_str();
            EXPECT_EQ(order.refusedFiles, 1u) << String(name).c_str();
        }
        EXPECT_FALSE(IsArtGenGpuFileName(String(kMaxArtGenGpuNameBytes + 1, 'a')));
        for (const StringView name : {"gem_red_1.png", "Knight (2)+low.glb", "console.png", "com10.png", "none.txt"}) {
            EXPECT_TRUE(IsArtGenGpuFileName(name)) << String(name).c_str();
        }
    }

    TEST(ArtGenGpuWireTest, AFileWithoutAUsableDigestSizeOrNumberIsRefused) {
        const String tooShort(63, 'a');
        const String notHex = tooShort + "g";
        const String rows = Format("{},{},{},{},{},{},{}", FileRow(0, "a.png", 1, tooShort), FileRow(1, "b.png", 1, notHex), FileRow(2, "c.png", kMaxArtGenGpuFileBytes + 1),
                                   R"({"n": 3, "name": "d.png", "size": -1, "sha256": "x"})", R"({"name": "e.png", "size": 1})", "7", FileRow(kMaxArtGenGpuFileNumber + 1, "f.png"));
        const ArtGenGpuOrder order = ReadOrder(DoneOrder(rows));
        EXPECT_TRUE(order.files.empty());
        EXPECT_EQ(order.refusedFiles, 7u);
        EXPECT_EQ(ReadOrder(DoneOrder(FileRow(0, "a.png", kMaxArtGenGpuFileBytes))).files.size(), 1u);
    }

    TEST(ArtGenGpuWireTest, ASecondFileOfOneNumberOrNameIsRefused) {
        const ArtGenGpuOrder order = ReadOrder(DoneOrder(Format("{},{},{},{}", FileRow(0, "a.png"), FileRow(0, "b.png"), FileRow(1, "A.PNG"), FileRow(2, "c.png"))));
        ASSERT_EQ(order.files.size(), 2u);
        EXPECT_EQ(order.files[1].name, "c.png");
        EXPECT_EQ(order.refusedFiles, 2u);
    }

    TEST(ArtGenGpuWireTest, ListsAndTextsAreCut) {
        String files;
        for (size_t i = 0; i < kMaxArtGenGpuFiles + 3; ++i) {
            files += Format("{}{}", i == 0 ? "" : ",", FileRow(static_cast<uint32_t>(i), Format("p{}.png", i)));
        }
        const ArtGenGpuOrder order = ReadOrder(DoneOrder(files));
        EXPECT_EQ(order.files.size(), kMaxArtGenGpuFiles);
        EXPECT_EQ(order.refusedFiles, 3u);

        String presets;
        for (size_t i = 0; i <= kMaxArtGenGpuPresets; ++i) {
            presets += Format(R"({}"p{}")", i == 0 ? "" : ",", i);
        }
        EXPECT_EQ(Require(ReadArtGenGpuStatus(Format(R"({{"machine": {{}}, "presets": [{}]}})", presets))).presets.size(), kMaxArtGenGpuPresets);

        // The two-byte letter straddles the cap, so it goes whole
        const String note = String(kMaxArtGenGpuNoteBytes - 1, 'a') + "\xC3\xA9" + "tail";
        EXPECT_EQ(ReadOrder(Format(R"({{"id": "o1", "note": "{}"}})", note)).note, String(kMaxArtGenGpuNoteBytes - 1, 'a'));
    }

    TEST(ArtGenGpuWireTest, ARecordOverTheCapIsLeftOutAndItsFileKept) {
        const String record = Format(R"(, "provenance": {{"prompt": "{}"}})", String(kMaxArtGenGpuProvenanceBytes, 'a'));
        const ArtGenGpuOrder order = ReadOrder(DoneOrder(FileRow(0, "a.png", 1, kDigest, record)));
        ASSERT_EQ(order.files.size(), 1u);
        EXPECT_TRUE(order.files[0].provenance.empty());
    }

    TEST(ArtGenGpuWireTest, ARefusalShowsItsDetail) {
        EXPECT_EQ(ReadArtGenGpuRefusal(R"({"detail": "the order names a preset\nwe lack"})"), "the order names a preset we lack");
        EXPECT_EQ(ReadArtGenGpuRefusal(R"({"detail": [{"msg": "count is too high"}]})"), "count is too high");
    }

    TEST(ArtGenGpuWireTest, APageInsteadOfAnAnswerIsNeverShown) {
        constexpr StringView kPage = "<html><body>secret-of-the-proxy</body></html>";
        EXPECT_EQ(ReadArtGenGpuRefusal(kPage), "");
        const auto order = ReadArtGenGpuOrder(kPage);
        ASSERT_FALSE(order.has_value());
        EXPECT_EQ(StringView(order.error()).find("secret"), StringView::npos) << order.error().c_str();
        const auto status = ReadArtGenGpuStatus(kPage);
        ASSERT_FALSE(status.has_value());
        EXPECT_EQ(StringView(status.error()).find("secret"), StringView::npos) << status.error().c_str();
        EXPECT_FALSE(ReadArtGenGpuOrderId(kPage).has_value());
        EXPECT_FALSE(ReadArtGenGpuOrders(kPage).has_value());
    }

    TEST(ArtGenGpuWireTest, TheNewOrderBodyHoldsTheOrderText) {
        const ArtGenGpuNewOrder order{"k-1", "chess", "coin", 4, "artgen-order: 1\n{\"preset\": \"coin\"}\n"};
        EXPECT_EQ(WriteArtGenGpuNewOrder(order), R"({"app":"chess","count":4,"key":"k-1","order":"artgen-order: 1\n{\"preset\": \"coin\"}\n","preset":"coin"})");
    }

    TEST(ArtGenGpuWireTest, AFilesChoiceIsReadAndAnotherWordIsUndecided) {
        const ArtGenGpuOrder order = ReadOrder(DoneOrder(Format("{},{},{},{}", FileRow(0, "a.png", 1, kDigest, R"(, "choice": "chosen")"), FileRow(1, "b.png", 1, kDigest, R"(, "choice": "rejected")"),
                                                                FileRow(2, "c.png", 1, kDigest, R"(, "choice": "starred")"), FileRow(3, "d.png"))));
        ASSERT_EQ(order.files.size(), 4u);
        EXPECT_EQ(order.files[0].choice, ArtGenGpuChoice::Chosen);
        EXPECT_EQ(order.files[1].choice, ArtGenGpuChoice::Rejected);
        EXPECT_EQ(order.files[2].choice, ArtGenGpuChoice::None);
        EXPECT_EQ(order.files[3].choice, ArtGenGpuChoice::None);
    }

    TEST(ArtGenGpuWireTest, TheChoiceBodyNamesTheFilesByNumber) {
        EXPECT_EQ(WriteArtGenGpuChoices({{2, ArtGenGpuChoice::Chosen}, {0, ArtGenGpuChoice::Rejected}, {1, ArtGenGpuChoice::None}}), R"({"files":{"2":"chosen","0":"rejected","1":"none"}})");
    }

    TEST(ArtGenGpuWireTest, TheRequestPathsNameTheOrder) {
        EXPECT_EQ(ArtGenGpuOrderPath("o1"), "/api/art/v1/orders/o1");
        EXPECT_EQ(ArtGenGpuCancelPath("o1"), "/api/art/v1/orders/o1/cancel");
        EXPECT_EQ(ArtGenGpuChoicePath("o1"), "/api/art/v1/orders/o1/choice");
        EXPECT_EQ(ArtGenGpuFilePath("o1", 3), "/api/art/v1/orders/o1/files/3");
    }

}  // namespace BECore::Tests
