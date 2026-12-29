#include <BECore/Control/JsonWriter.h>
#include <Common/ControlTestSupport.h>
#include <Common/JsonDoc.h>
#include <Common/JsonEdit.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>
#include <chrono>
#include <cstdio>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        ArtGenSet MakeSet() {
            ArtGenSet set;
            set.name = "knights-20261117-123456";
            set.created = "2026-11-17T12:34:56Z";
            set.preset = "pixel_pieces";
            set.count = 3;
            set.seed = 4242;
            ArtGenSetJob first;
            first.name = "white_knight";
            first.subject = "a white knight";
            first.state = ArtGenSetJobState::Done;
            first.variants.push_back({4242, "white_knight/white_knight_4242.png", "white_knight/white_knight_4242.artgen.json", "image"});
            first.variants.push_back({4243, "white_knight/white_knight_4243.png", "white_knight/white_knight_4243.artgen.json", "image"});
            first.pick = 4243;
            first.accepted = ArtGenSetAccepted{"white_knight", "2026-11-17T13:00:00Z", false};
            set.jobs.push_back(std::move(first));
            ArtGenSetJob second;
            second.name = "black_knight";
            second.subject = "a black knight";
            second.state = ArtGenSetJobState::Failed;
            second.error = "the generator is not ready";
            set.jobs.push_back(std::move(second));
            return set;
        }

        /// The manifest `WriteArtGenSet` writes: a test makes a manifest with one defect out of it with `JsonWith` / `JsonWithout`
        String ManifestOf(const ArtGenSet& set) {
            String text;
            JsonWriter writer(text);
            WriteArtGenSet(writer, set);
            return text;
        }

        std::expected<ArtGenSet, String> ReadText(StringView manifest) {
            const JsonDoc doc{manifest};
            return ReadArtGenSet(doc);
        }

        std::expected<ArtGenSet, String> ReadText(const String& manifest) {
            return ReadText(StringView(manifest.c_str(), manifest.size()));
        }

        /// The text of the member @p key of a manifest as it is written; empty when there is none
        String MemberText(const String& manifest, StringView key) {
            const JsonDoc doc{StringView(manifest.c_str(), manifest.size())};
            return RawOf(doc.Root(), key);
        }

        constexpr StringView kMinimalManifest = R"({"manifest":1,"set":"s","kind":"image","preset":"p","count":2,"seed":7,"jobs":[{"name":"a","subject":"x","state":"Pending","variants":[]}]})";

        String ErrorOf(const std::expected<ArtGenSet, String>& result) {
            EXPECT_FALSE(result.has_value());
            return result ? String() : result.error();
        }

    }  // namespace

    TEST(ArtGenSetTest, JsonRoundTrip) {
        const ArtGenSet set = MakeSet();
        const String text = ManifestOf(set);
        const JsonDoc json{StringView(text.c_str(), text.size())};
        EXPECT_EQ(IntOf(json.Root(), "manifest"), Optional<int64_t>(kArtGenManifestFormat));

        const auto back = ReadText(text);
        ASSERT_TRUE(back.has_value()) << back.error();
        EXPECT_EQ(ManifestOf(*back), text);
        EXPECT_EQ(back->name, set.name);
        EXPECT_EQ(back->seed, 4242);
        ASSERT_EQ(back->jobs.size(), 2u);
        EXPECT_EQ(back->jobs[0].pick, Optional<int64_t>(4243));
        EXPECT_EQ(back->jobs[0].accepted->as, "white_knight");
        EXPECT_EQ(back->jobs[1].state, ArtGenSetJobState::Failed);
        EXPECT_EQ(back->jobs[1].error, "the generator is not ready");
        EXPECT_FALSE(back->jobs[1].pick.has_value());
        EXPECT_FALSE(back->jobs[1].accepted.has_value());
    }

    TEST(ArtGenSetTest, KeptRoundTripsBothWays) {
        for (const bool kept : {false, true}) {
            ArtGenSet set = MakeSet();
            set.jobs[0].accepted->kept = kept;
            const String text = ManifestOf(set);
            const JsonDoc json{StringView(text.c_str(), text.size())};
            EXPECT_EQ(BoolOf(MemberOf(ItemAt(MemberOf(json.Root(), "jobs"), 0), "accepted"), "kept"), Optional<bool>(kept));
            const auto back = ReadText(text);
            ASSERT_TRUE(back.has_value()) << back.error();
            EXPECT_EQ(back->jobs[0].accepted->kept, kept);
        }
    }

    TEST(ArtGenSetTest, AManifestWithoutKeptReadsAsKept) {
        const auto set = ReadText(JsonWithout(ManifestOf(MakeSet()), "/jobs/0/accepted/kept"));
        ASSERT_TRUE(set.has_value()) << set.error();
        EXPECT_TRUE(set->jobs[0].accepted->kept);
        EXPECT_FALSE(IsLive(set->jobs[0]));
    }

    TEST(ArtGenSetTest, KeptOfAWrongTypeNamesTheAcceptedObject) {
        for (const StringView value : {StringView(R"("yes")"), StringView("1"), StringView("null")}) {
            const String error = ErrorOf(ReadText(JsonWith(ManifestOf(MakeSet()), "/jobs/0/accepted/kept", value)));
            EXPECT_TRUE(Contains(error, "jobs[0].accepted")) << error;
            EXPECT_TRUE(Contains(error, "'kept'")) << error;
        }
    }

    TEST(ArtGenSetTest, TheManifestBytesAreCompactSortedAndCarryTheDraftAsItIs) {
        ArtGenSet set;
        set.name = "s";
        set.created = "2026-11-17T12:34:56Z";
        set.kind = "image";
        set.preset = "form";
        set.presetData = R"({"prompt":"p","workflow":"w"})";
        set.count = 2;
        set.seed = 7;
        set.atlas = "pieces";
        set.reference = ArtGenReference{"style", "a.png", Optional<double>(0.5)};
        set.processing = ArtGenSetProcessing{ArtGenImageSettings{true, 5, 128}, ArtGenImageFrame{1, 2, 10, 12, 5, 6}};
        ArtGenSetJob job;
        job.name = "a";
        job.subject = "x \"y\"";
        job.state = ArtGenSetJobState::Done;
        job.variants.push_back({7, "a/a_7.png", "a/a_7.artgen.json", "image"});
        job.pick = 7;
        job.accepted = ArtGenSetAccepted{"a", "2026-11-17T13:00:00Z", true};
        job.more = ArtGenSetMore{9, 3};
        set.jobs.push_back(std::move(job));

        String text;
        {
            JsonWriter writer(text);
            WriteArtGenSet(writer, set, StringView("Complete"));
        }
        EXPECT_EQ(text, R"({"atlas":"pieces","count":2,"created":"2026-11-17T12:34:56Z","jobs":[{"accepted":{"as":"a","date":"2026-11-17T13:00:00Z","kept":true},"error":"",)"
                        R"("more":{"count":3,"seed":9},"name":"a","pick":7,"state":"Done","subject":"x \"y\"","variants":[{"file":"a/a_7.png","kind":"image",)"
                        R"("provenance":"a/a_7.artgen.json","seed":7}]}],"kind":"image","manifest":1,"preset":"form","presetData":{"prompt":"p","workflow":"w"},)"
                        R"("processing":{"frame":{"h":12,"outHeight":6,"outWidth":5,"w":10,"x":1,"y":2},"settings":{"maxSize":128,"padding":5,"trim":true}},)"
                        R"("reference":{"image":"a.png","mode":"style","weight":0.5},"seed":7,"set":"s","state":"Complete"})");

        const JsonDoc doc{StringView(text)};
        const auto back = ReadArtGenSet(doc);
        ASSERT_TRUE(back.has_value()) << back.error();
        EXPECT_EQ(back->presetData, set.presetData);
        ASSERT_TRUE(back->jobs[0].more.has_value());
        EXPECT_EQ(back->jobs[0].more->seed, 9);
        EXPECT_EQ(back->jobs[0].more->count, 3);
        EXPECT_EQ(back->processing, set.processing);
        EXPECT_EQ(back->reference, set.reference);
    }

    TEST(ArtGenSetTest, ADraftIsKeptAsItsSortedCompactText) {
        const JsonDoc doc{R"({"manifest":1,"set":"s","kind":"image","preset":"p","count":2,"seed":7,"presetData":{ "b" : [1, 2], "a" : {"y":1,"x":2} },)"
                          R"("jobs":[{"name":"a","subject":"x","state":"Pending"}]})"};
        const auto set = ReadArtGenSet(doc);
        ASSERT_TRUE(set.has_value()) << set.error();
        EXPECT_EQ(set->presetData, R"({"a":{"x":2,"y":1},"b":[1,2]})");
    }

    TEST(ArtGenSetTest, OfTwoEqualKeysTheFirstIsRead) {
        const JsonDoc doc{R"({"manifest":1,"set":"first","set":"second","kind":"image","preset":"p","count":2,"seed":7,)"
                          R"("jobs":[{"name":"a","subject":"x","state":"Pending"}]})"};
        const auto set = ReadArtGenSet(doc);
        ASSERT_TRUE(set.has_value()) << set.error();
        EXPECT_EQ(set->name, "first");
    }

    TEST(ArtGenSetTest, ADraftThatIsNotAnObjectIsRefused) {
        for (const StringView draft : {StringView("3"), StringView("[]"), StringView("\"x\"")}) {
            const String text = Format(R"({{"manifest":1,"set":"s","kind":"image","preset":"p","count":2,"seed":7,"presetData":{},"jobs":[{{"name":"a","subject":"x","state":"Pending"}}]}})", draft);
            const JsonDoc doc{StringView(text)};
            EXPECT_TRUE(Contains(ErrorOf(ReadArtGenSet(doc)), "'presetData' must be an object or null")) << String(draft).c_str();
        }
    }

    TEST(ArtGenSetTest, AnInvalidViewIsNotAManifest) {
        EXPECT_TRUE(Contains(ErrorOf(ReadArtGenSet(JsonDoc("{not json"))), "not a JSON object"));
    }

    TEST(ArtGenSetTest, JsonKeepsADraftsPresetData) {
        ArtGenSet set = MakeSet();
        set.presetData = R"({"prompt":"p","workflow":"w"})";
        const auto back = ReadText(ManifestOf(set));
        ASSERT_TRUE(back.has_value()) << back.error();
        EXPECT_EQ(back->presetData, set.presetData);

        const auto byName = ReadText(ManifestOf(MakeSet()));
        ASSERT_TRUE(byName.has_value());
        EXPECT_TRUE(byName->presetData.empty());
        EXPECT_EQ(MemberText(ManifestOf(MakeSet()), "presetData"), "null");
    }

    TEST(ArtGenSetTest, ProcessingRoundTripsAndAManifestWithoutItReadsAsNone) {
        ArtGenSet set = MakeSet();
        EXPECT_EQ(MemberText(ManifestOf(set), "processing"), "null");
        const auto without = ReadText(ManifestOf(set));
        ASSERT_TRUE(without.has_value()) << without.error();
        EXPECT_FALSE(without->processing.has_value());
        ArtGenSet untouched = MakeSet();
        untouched.jobs[0].accepted.reset();
        EXPECT_FALSE(IsLegacyAccepted(untouched)) << "nothing accepted, nothing legacy";
        EXPECT_TRUE(IsLegacyAccepted(set)) << "a row accepted and no processing: accepted before frames existed";

        set.processing = ArtGenSetProcessing{ArtGenImageSettings{true, 5, 128}, ArtGenImageFrame{10, 20, 300, 400, 96, 128}};
        EXPECT_FALSE(IsLegacyAccepted(set));
        const String text = ManifestOf(set);
        const JsonDoc json{StringView(text.c_str(), text.size())};
        EXPECT_EQ(IntOf(MemberOf(MemberOf(json.Root(), "processing"), "frame"), "outHeight"), Optional<int64_t>(128));
        const auto back = ReadText(text);
        ASSERT_TRUE(back.has_value()) << back.error();
        EXPECT_EQ(back->processing, set.processing);
        EXPECT_EQ(ManifestOf(*back), text);
    }

    TEST(ArtGenSetTest, AProcessingOfTheWrongShapeIsAnErrorThatSaysWhere) {
        struct Case {
            const char* processing;
            const char* where;
        };
        const Array<Case, 5> cases{Case{R"("yes")", "manifest.processing: must be an object"}, Case{R"({"settings":{}})", "manifest.processing: needs 'settings' and 'frame'"},
                                   Case{R"({"settings":{"padding":99},"frame":{"x":0,"y":0,"w":10,"h":10,"outWidth":5,"outHeight":5}})", "manifest.processing.settings:"},
                                   Case{R"({"settings":{},"frame":{"x":0,"y":0,"w":10,"h":10,"outWidth":50,"outHeight":5}})", "manifest.processing.frame:"},
                                   Case{R"({"settings":{},"frame":{"x":0,"y":0,"w":"wide","h":10,"outWidth":5,"outHeight":5}})", "manifest.processing.frame:"}};
        for (const Case& item : cases) {
            const String error = ErrorOf(ReadText(JsonWith(ManifestOf(MakeSet()), "/processing", item.processing)));
            EXPECT_TRUE(Contains(error, item.where)) << item.processing << " -> " << error;
        }
    }

    TEST(ArtGenSetTest, AReferenceRoundTripsWithAndWithoutAWeight) {
        ArtGenSet set = MakeSet();
        EXPECT_EQ(MemberText(ManifestOf(set), "reference"), "null") << "no reference: the key is there, null";

        for (const Optional<double> weight : {Optional<double>(), Optional<double>(0.6)}) {
            set.reference = ArtGenReference{"style", "assets/artgen/white_knight.png", weight};
            if (weight) {
                set.reference->moreImages = {"assets/artgen/white_rook.png", "sketches/king.png"};
            }
            const String text = ManifestOf(set);
            const JsonDoc json{StringView(text.c_str(), text.size())};
            EXPECT_EQ(StringOf(MemberOf(json.Root(), "reference"), "mode"), "style");
            EXPECT_EQ(MemberOf(json.Root(), "reference").Find("weight").has_value(), weight.has_value());
            const auto back = ReadText(text);
            ASSERT_TRUE(back.has_value()) << back.error();
            EXPECT_EQ(back->reference, set.reference);
            EXPECT_EQ(ManifestOf(*back), text);
        }
    }

    TEST(ArtGenSetTest, AManifestWithoutAReferenceOrWithANullOneReadsAsNone) {
        const String withoutText = JsonWithout(ManifestOf(MakeSet()), "/reference");
        const auto without = ReadText(withoutText);
        ASSERT_TRUE(without.has_value()) << without.error();
        EXPECT_FALSE(without->reference.has_value());
        EXPECT_EQ(kArtGenManifestFormat, 1) << "an additive key: the format number stays";

        const auto minimal = ReadText(kMinimalManifest);
        ASSERT_TRUE(minimal.has_value()) << minimal.error();
        EXPECT_FALSE(minimal->reference.has_value());
        EXPECT_EQ(MemberText(ManifestOf(*minimal), "reference"), "null") << "rewritten as none, nothing invented";

        const auto nulled = ReadText(JsonWith(withoutText, "/reference", "null"));
        ASSERT_TRUE(nulled.has_value()) << nulled.error();
        EXPECT_FALSE(nulled->reference.has_value());
    }

    TEST(ArtGenSetTest, AReferenceOfTheWrongShapeIsAnErrorThatNamesItsKey) {
        struct Case {
            const char* reference;
            const char* where;
        };
        const Array<Case, 5> cases{Case{R"("yes")", "'reference'"}, Case{R"({"image":"a.png"})", "'reference.mode'"}, Case{R"({"mode":"init"})", "'reference.image'"},
                                   Case{R"({"mode":"style","image":""})", "'reference.image'"}, Case{R"({"mode":"style","image":"a.png","weight":"x"})", "'reference.weight'"}};
        for (const Case& item : cases) {
            const String error = ErrorOf(ReadText(JsonWith(ManifestOf(MakeSet()), "/reference", item.reference)));
            EXPECT_TRUE(Contains(error, "manifest: ")) << error;
            EXPECT_TRUE(Contains(error, item.where)) << item.reference << " -> " << error;
        }
    }

    TEST(ArtGenSetTest, AnAtlasGroupRoundTripsAndNoGroupIsWrittenAsNull) {
        ArtGenSet set = MakeSet();
        EXPECT_EQ(MemberText(ManifestOf(set), "atlas"), "null") << "no group: the key is there, null";

        set.atlas = "pieces";
        const String text = ManifestOf(set);
        EXPECT_EQ(MemberText(text, "atlas"), R"("pieces")");
        const auto back = ReadText(text);
        ASSERT_TRUE(back.has_value()) << back.error();
        EXPECT_EQ(back->atlas, "pieces");
        EXPECT_EQ(ManifestOf(*back), text);
    }

    TEST(ArtGenSetTest, AManifestFromBeforeAtlasesOrWithANullOneReadsAsNoGroup) {
        const String withoutText = JsonWithout(ManifestOf(MakeSet()), "/atlas");
        const auto without = ReadText(withoutText);
        ASSERT_TRUE(without.has_value()) << without.error();
        EXPECT_TRUE(without->atlas.empty());

        const auto minimal = ReadText(kMinimalManifest);
        ASSERT_TRUE(minimal.has_value()) << minimal.error();
        EXPECT_TRUE(minimal->atlas.empty());
        EXPECT_EQ(MemberText(ManifestOf(*minimal), "atlas"), "null") << "rewritten as none, nothing invented";

        const auto nulled = ReadText(JsonWith(withoutText, "/atlas", "null"));
        ASSERT_TRUE(nulled.has_value()) << nulled.error();
        EXPECT_TRUE(nulled->atlas.empty());
    }

    TEST(ArtGenSetTest, AnAtlasGroupThatIsNotAGroupNameIsAnErrorThatNamesTheKey) {
        for (const char* bad : {"5", R"("")", R"("a b")", R"("../x")", "[]", "true"}) {
            const String error = ErrorOf(ReadText(JsonWith(ManifestOf(MakeSet()), "/atlas", bad)));
            EXPECT_TRUE(Contains(error, "manifest: ")) << error;
            EXPECT_TRUE(Contains(error, "'atlas'")) << bad << " -> " << error;
        }
    }

    TEST(ArtGenSetTest, PathsInTheManifestUseForwardSlashes) {
        const String text = ManifestOf(MakeSet());
        const JsonDoc json{StringView(text.c_str(), text.size())};
        const JsonView variant = ItemAt(MemberOf(ItemAt(MemberOf(json.Root(), "jobs"), 0), "variants"), 0);
        const String file = StringOf(variant, "file");
        EXPECT_EQ(file, "white_knight/white_knight_4242.png");
        EXPECT_EQ(file.find('\\'), String::npos);
    }

    TEST(ArtGenSetTest, MinimalManifestReads) {
        const auto set = ReadText(kMinimalManifest);
        ASSERT_TRUE(set.has_value()) << set.error();
        EXPECT_EQ(set->jobs.size(), 1u);
        EXPECT_EQ(set->jobs[0].state, ArtGenSetJobState::Pending);
        EXPECT_TRUE(set->created.empty());
    }

    TEST(ArtGenSetTest, ASetOfModelsReadsBack) {
        const JsonDoc doc{R"({"manifest":1,"set":"s","kind":"model","preset":"p","count":2,"seed":7,"jobs":[{"name":"a","subject":"x","state":"Done",)"
                          R"("variants":[{"seed":7,"file":"a/a_7.glb","kind":"model"}],"pick":7}]})"};
        const auto set = ReadArtGenSet(doc);
        ASSERT_TRUE(set.has_value()) << set.error();
        EXPECT_EQ(set->kind, "model");
        EXPECT_EQ(At(At(set->jobs, 0).variants, 0).kind, "model");
    }

    TEST(ArtGenSetTest, UnknownKeysAreIgnored) {
        const String future = JsonWith(kMinimalManifest, "/future", "1");
        EXPECT_TRUE(ReadText(JsonWith(future, "/jobs/0/note", R"("x")")).has_value());
    }

    TEST(ArtGenSetTest, UnknownFormatNumberIsRefused) {
        EXPECT_TRUE(Contains(ErrorOf(ReadText(JsonWith(kMinimalManifest, "/manifest", "2"))), "format 2"));
        EXPECT_FALSE(ReadText(JsonWithout(kMinimalManifest, "/manifest")).has_value());
        EXPECT_FALSE(ReadText(StringView("[]")).has_value());
    }

    TEST(ArtGenSetTest, WrongTypesAreErrorsNotAborts) {
        struct Case {
            const char* path;
            const char* value;
            const char* mentions;
        };
        const Case cases[] = {
            {"/set", "5", "'set'"},
            {"/set", R"("bad name!")", "not a valid set name"},
            {"/kind", R"("video")", "kind"},
            {"/count", R"("4")", "'count'"},
            {"/count", "0", "'count'"},
            {"/count", "17", "'count'"},
            {"/seed", "1.5", "'seed'"},
            {"/preset", "3", "'preset'"},
            {"/presetData", "3", "presetData"},
            {"/jobs", R"("x")", "'jobs'"},
            {"/jobs", "[]", "'jobs'"},
        };
        for (const auto& item : cases) {
            const String error = ErrorOf(ReadText(JsonWith(kMinimalManifest, item.path, item.value)));
            EXPECT_TRUE(Contains(error, item.mentions)) << item.path << ": " << error;
        }
    }

    TEST(ArtGenSetTest, WrongJobMembersNameTheJob) {
        struct Case {
            const char* member;
            const char* value;
            const char* mentions;
        };
        const Case cases[] = {
            {"name", "3", "jobs[0]: 'name'"},
            {"name", R"("a b")", "not a valid name"},
            {"subject", "null", "'subject'"},
            {"state", R"("Sleeping")", "unknown state 'Sleeping'"},
            {"state", "1", "'state'"},
            {"error", "1", "'error'"},
            {"variants", R"("x")", "'variants'"},
            {"variants", "[1]", "jobs[0].variants[0]: must be an object"},
            {"variants", R"([{"seed":"1","file":"a.png"}])", "'seed'"},
            {"variants", R"([{"seed":1}])", "'file'"},
            {"variants", R"([{"seed":1,"file":"a.png","kind":"video"}])", "kind"},
            {"pick", R"("x")", "'pick'"},
            {"pick", "99", "not a seed"},
            {"accepted", "1", "'accepted'"},
            {"accepted", R"({"date":"x"})", "'as'"},
        };
        for (const auto& item : cases) {
            const String error = ErrorOf(ReadText(JsonWith(kMinimalManifest, Format("/jobs/0/{}", item.member), item.value)));
            EXPECT_TRUE(Contains(error, item.mentions)) << item.member << ": " << error;
        }
    }

    TEST(ArtGenSetTest, DuplicateJobNamesAreRefused) {
        const JsonDoc minimal{kMinimalManifest};
        const String twice = JsonWith(kMinimalManifest, "/jobs/-", ItemAt(MemberOf(minimal.Root(), "jobs"), 0).Raw());
        EXPECT_TRUE(Contains(ErrorOf(ReadText(twice)), "used twice"));

        const String cased = JsonWith(twice, "/jobs/1/name", R"("A")");
        EXPECT_TRUE(Contains(ErrorOf(ReadText(cased)), "used twice"));
    }

    TEST(ArtGenSetTest, APickOfAVariantReads) {
        const String withVariant = JsonWith(kMinimalManifest, "/jobs/0/variants", R"([{"seed":5,"file":"a/a_5.png","provenance":"a/a_5.artgen.json"}])");
        const auto set = ReadText(JsonWith(withVariant, "/jobs/0/pick", "5"));
        ASSERT_TRUE(set.has_value()) << set.error();
        EXPECT_EQ(set->jobs[0].pick, Optional<int64_t>(5));
    }

    TEST(ArtGenSetTest, NameFromSubject) {
        EXPECT_EQ(ArtGenNameFromSubject("White Knight!"), "white_knight");
        EXPECT_EQ(ArtGenNameFromSubject("  a -- b  "), "a_b");
        EXPECT_EQ(ArtGenNameFromSubject("Rook 2"), "rook_2");
        EXPECT_EQ(ArtGenNameFromSubject("Con"), "con_1");
        EXPECT_EQ(ArtGenNameFromSubject("!!!"), "");
        EXPECT_EQ(ArtGenNameFromSubject(""), "");
        const String longName = ArtGenNameFromSubject(Format("{} b", String(100, 'a')));
        EXPECT_EQ(longName.size(), 64u);
        EXPECT_NE(longName.back(), '_');
    }

    namespace {

        void TypeSubject(ArtGenSubjectRow& row, const char* text) {
            std::snprintf(row.subject, sizeof(row.subject), "%s", text);
            ArtGenRowSubjectEdited(row);
        }

        void TypeName(ArtGenSubjectRow& row, const char* text) {
            std::snprintf(row.name, sizeof(row.name), "%s", text);
            ArtGenRowNameEdited(row);
        }

    }  // namespace

    TEST(ArtGenSetTest, RowNameFollowsTheSubjectUntilTypedByHand) {
        ArtGenSubjectRow row;
        TypeSubject(row, "white knight");
        EXPECT_STREQ(row.name, "white_knight");
        TypeSubject(row, "White Knight II");
        EXPECT_STREQ(row.name, "white_knight_ii");

        TypeName(row, "wn");
        TypeSubject(row, "a different subject");
        EXPECT_STREQ(row.name, "wn");
    }

    TEST(ArtGenSetTest, AnEmptiedRowNameFollowsAgain) {
        ArtGenSubjectRow row;
        TypeSubject(row, "rook");
        TypeName(row, "r");
        TypeName(row, "");
        EXPECT_STREQ(row.name, "rook");
        TypeSubject(row, "black rook");
        EXPECT_STREQ(row.name, "black_rook");
    }

    TEST(ArtGenSetTest, RowSubjectWithNoLetterSuggestsNothing) {
        ArtGenSubjectRow row;
        TypeSubject(row, "white knight");
        TypeSubject(row, "!!!");
        EXPECT_STREQ(row.name, "");
    }

    TEST(ArtGenSetTest, SubjectsFromRowsSkipEmptyAndKeepTheRowNumberInErrors) {
        Vector<ArtGenSubjectRow> rows(4);
        TypeSubject(rows[0], "White Knight");
        TypeSubject(rows[2], "  black rook  ");
        TypeName(rows[2], "br");
        const auto subjects = ArtGenSubjectsFromRows(rows);
        ASSERT_TRUE(subjects.has_value()) << subjects.error();
        ASSERT_EQ(subjects->size(), 2u);
        EXPECT_EQ((*subjects)[0].name, "white_knight");
        EXPECT_EQ((*subjects)[0].subject, "White Knight");
        EXPECT_EQ((*subjects)[1].name, "br");
        EXPECT_EQ((*subjects)[1].subject, "black rook");

        TypeSubject(rows[3], "another");
        TypeName(rows[3], "br");
        const auto twice = ArtGenSubjectsFromRows(rows);
        ASSERT_FALSE(twice.has_value());
        EXPECT_TRUE(Contains(twice.error(), "row 4")) << twice.error();
        EXPECT_TRUE(Contains(twice.error(), "row 3")) << twice.error();
    }

    TEST(ArtGenSetTest, NamesThatDifferInLetterCaseOnlyAreOneName) {
        const auto listed = CheckArtGenSubjects({{"K", "white king"}, {"k", "black king"}});
        ASSERT_FALSE(listed.has_value());
        EXPECT_TRUE(Contains(listed.error(), "'k' is already used by subject 1 ('K')")) << listed.error();

        const auto parsed = ParseArtGenSubjects("K: white king\nk: black king");
        ASSERT_FALSE(parsed.has_value());
        EXPECT_TRUE(Contains(parsed.error(), "'k' is already used by line 1 ('K')")) << parsed.error();

        Vector<ArtGenSubjectRow> rows(2);
        TypeSubject(rows[0], "white king");
        TypeName(rows[0], "K");
        TypeSubject(rows[1], "black king");
        TypeName(rows[1], "k");
        const auto typed = ArtGenSubjectsFromRows(rows);
        ASSERT_FALSE(typed.has_value());
        EXPECT_TRUE(Contains(typed.error(), "'k' is already used by row 1 ('K')")) << typed.error();
    }

    TEST(ArtGenSetTest, SubjectsFromRowsRefuseABadNameAndNoSubjects) {
        Vector<ArtGenSubjectRow> rows(2);
        EXPECT_FALSE(ArtGenSubjectsFromRows(rows).has_value());
        TypeSubject(rows[1], "knight");
        TypeName(rows[1], "a b");
        const auto bad = ArtGenSubjectsFromRows(rows);
        ASSERT_FALSE(bad.has_value());
        EXPECT_TRUE(Contains(bad.error(), "row 2")) << bad.error();

        TypeSubject(rows[1], "!!!");
        TypeName(rows[1], "");
        const auto unnamed = ArtGenSubjectsFromRows(rows);
        ASSERT_FALSE(unnamed.has_value());
        EXPECT_TRUE(Contains(unnamed.error(), "no letter or digit")) << unnamed.error();
    }

    TEST(ArtGenSetTest, SubjectLines) {
        const auto subjects = ParseArtGenSubjects("White Knight\n  black rook  \r\nqueen: a crowned queen\n");
        ASSERT_TRUE(subjects.has_value()) << subjects.error();
        ASSERT_EQ(subjects->size(), 3u);
        EXPECT_EQ((*subjects)[0].name, "white_knight");
        EXPECT_EQ((*subjects)[0].subject, "White Knight");
        EXPECT_EQ((*subjects)[1].name, "black_rook");
        EXPECT_EQ((*subjects)[1].subject, "black rook");
        EXPECT_EQ((*subjects)[2].name, "queen");
        EXPECT_EQ((*subjects)[2].subject, "a crowned queen");
    }

    TEST(ArtGenSetTest, SubjectLinesSkipEmptyAndComments) {
        const auto subjects = ParseArtGenSubjects("# pieces\n\n   \nknight\n  # not this\nrook");
        ASSERT_TRUE(subjects.has_value()) << subjects.error();
        ASSERT_EQ(subjects->size(), 2u);
        EXPECT_EQ((*subjects)[0].name, "knight");
        EXPECT_EQ((*subjects)[1].name, "rook");
    }

    TEST(ArtGenSetTest, ATextBeforeTheColonThatIsNotANameIsPartOfTheSubject) {
        const auto subjects = ParseArtGenSubjects("a cat: sitting\nA B: c");
        ASSERT_TRUE(subjects.has_value()) << subjects.error();
        EXPECT_EQ((*subjects)[0].name, "a_cat_sitting");
        EXPECT_EQ((*subjects)[0].subject, "a cat: sitting");
        EXPECT_EQ((*subjects)[1].name, "a_b_c");
    }

    TEST(ArtGenSetTest, NameWithNoSubjectIsAnError) {
        const auto subjects = ParseArtGenSubjects("knight\nrook:   ");
        ASSERT_FALSE(subjects.has_value());
        EXPECT_TRUE(Contains(subjects.error(), "line 2"));
    }

    TEST(ArtGenSetTest, DuplicateNamesNameBothLines) {
        const auto subjects = ParseArtGenSubjects("white knight\n# x\nWhite  Knight!");
        ASSERT_FALSE(subjects.has_value());
        EXPECT_TRUE(Contains(subjects.error(), "line 3"));
        EXPECT_TRUE(Contains(subjects.error(), "line 1"));
        EXPECT_TRUE(Contains(subjects.error(), "white_knight"));
    }

    TEST(ArtGenSetTest, ASubjectWithNoLettersIsAnError) {
        const auto subjects = ParseArtGenSubjects("ok\n???");
        ASSERT_FALSE(subjects.has_value());
        EXPECT_TRUE(Contains(subjects.error(), "line 2"));
    }

    TEST(ArtGenSetTest, NoSubjectsIsAnError) {
        EXPECT_FALSE(ParseArtGenSubjects("").has_value());
        EXPECT_FALSE(ParseArtGenSubjects("# only a comment\n\n").has_value());
    }

    TEST(ArtGenSetTest, AtMostSixtyFourJobs) {
        String text;
        for (int32_t index = 0; index < kMaxSetJobs; ++index) {
            text += Format("job{}: subject {}\n", index, index);
        }
        const auto full = ParseArtGenSubjects(text);
        ASSERT_TRUE(full.has_value()) << full.error();
        EXPECT_EQ(full->size(), static_cast<size_t>(kMaxSetJobs));

        text += "one_more: subject\n";
        const auto over = ParseArtGenSubjects(text);
        ASSERT_FALSE(over.has_value());
        EXPECT_TRUE(Contains(over.error(), Format("line {}", kMaxSetJobs + 1)));
    }

    TEST(ArtGenSetTest, CheckSubjectsOfAControlCall) {
        EXPECT_TRUE(CheckArtGenSubjects({{"a", "x"}, {"b", "y"}}).has_value());
        EXPECT_FALSE(CheckArtGenSubjects({}).has_value());
        EXPECT_FALSE(CheckArtGenSubjects({{"a b", "x"}}).has_value());
        EXPECT_FALSE(CheckArtGenSubjects({{"a", "x"}, {"a", "y"}}).has_value());
        EXPECT_FALSE(CheckArtGenSubjects({{"a", "   "}}).has_value());
        Vector<ArtGenSubject> many;
        for (int32_t index = 0; index <= kMaxSetJobs; ++index) {
            many.push_back({Format("j{}", index), "x"});
        }
        EXPECT_FALSE(CheckArtGenSubjects(many).has_value());
    }

    TEST(ArtGenSetTest, DefaultNameAndTimestampAreUtc) {
        using namespace std::chrono;
        const system_clock::time_point time = sys_days{year{2026} / November / 17} + hours{12} + minutes{34} + seconds{56};
        EXPECT_EQ(DefaultArtGenSetName("pixel_pieces", time), "pixel_pieces-20261117-123456");
        EXPECT_EQ(ArtGenTimestamp(time), "2026-11-17T12:34:56Z");

        const sys_days epoch = sys_days{year{1970} / January / 1};
        EXPECT_EQ(ArtGenTimestamp(epoch), "1970-01-01T00:00:00Z");
    }

    TEST(ArtGenSetTest, ATimestampParsesBackToTheSameSecond) {
        using namespace std::chrono;
        const system_clock::time_point time = sys_days{year{2026} / November / 17} + hours{12} + minutes{34} + seconds{56};
        const auto parsed = ParseArtGenTimestamp("2026-11-17T12:34:56Z");
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(*parsed, time);
        EXPECT_EQ(ArtGenTimestamp(*parsed), "2026-11-17T12:34:56Z");
        EXPECT_EQ(ArtGenTimestamp(*ParseArtGenTimestamp("1970-01-01T00:00:00Z")), "1970-01-01T00:00:00Z");
    }

    TEST(ArtGenSetTest, ATextThatIsNotTheTimestampFormatDoesNotParse) {
        for (const StringView text : {"", "2026-11-17", "2026-11-17 12:34:56Z", "2026-11-17T12:34:56", "2026-11-17T12:34:56+01:00", "2026-11-17T12:34:5xZ", "2026-13-17T12:34:56Z",
                                      "2026-02-30T12:34:56Z", "2026-11-17T24:00:00Z", "2026-11-17T12:60:00Z", "2026-11-17T12:34:60Z", "20261117T123456Z"}) {
            EXPECT_FALSE(ParseArtGenTimestamp(text).has_value()) << String(text).c_str();
        }
    }

    TEST(ArtGenSetTest, AnAcceptDateSortsAfterTheLatestOtherDate) {
        using namespace std::chrono;
        const system_clock::time_point now = sys_days{year{2026} / November / 17} + hours{12} + minutes{34} + seconds{56} + milliseconds{700};
        EXPECT_EQ(ArtGenAcceptDate(now, ""), "2026-11-17T12:34:56Z") << "no other date: the stamp of now";
        EXPECT_EQ(ArtGenAcceptDate(now, "2026-11-17T12:34:55Z"), "2026-11-17T12:34:56Z") << "an earlier one changes nothing";
        EXPECT_EQ(ArtGenAcceptDate(now, "2026-11-17T12:34:56Z"), "2026-11-17T12:34:57Z") << "the same second is a tie: the next second";
        EXPECT_EQ(ArtGenAcceptDate(now, "2026-11-17T12:59:59Z"), "2026-11-17T13:00:00Z") << "later: one second after it, across the minute and the hour";
        EXPECT_EQ(ArtGenAcceptDate(now, "2999-01-01T00:00:00Z"), "2999-01-01T00:00:01Z");
        EXPECT_EQ(ArtGenAcceptDate(now, "not a date"), "2026-11-17T12:34:56Z") << "an unparsable one is ignored";
    }

    TEST(ArtGenSetTest, DefaultNameStaysAValidName) {
        using namespace std::chrono;
        const system_clock::time_point time = sys_days{year{2026} / January / 2} + hours{3};
        const String longName = DefaultArtGenSetName(String(64, 'x'), time);
        EXPECT_LE(longName.size(), 64u);
        EXPECT_TRUE(Contains(longName, "-20260102-030000"));
        EXPECT_EQ(DefaultArtGenSetName("my preset!", time), "my_preset_-20260102-030000");
        EXPECT_EQ(DefaultArtGenSetName("", time), "set-20260102-030000");
    }

    TEST(ArtGenSetTest, ANumberedDefaultNameKeepsTheWholeAValidName) {
        const std::chrono::system_clock::time_point time = std::chrono::sys_days{std::chrono::year{2026} / std::chrono::January / 2} + std::chrono::hours{3};
        EXPECT_EQ(DefaultArtGenSetName("wood", time, 1), DefaultArtGenSetName("wood", time));
        EXPECT_EQ(DefaultArtGenSetName("wood", time, 2), "wood-20260102-030000-2");
        EXPECT_EQ(DefaultArtGenSetName("wood", time, 13), "wood-20260102-030000-13");
        const String longName(70, 'p');
        for (const int32_t attempt : {1, 2, 9, 10, 100}) {
            const String name = DefaultArtGenSetName(longName, time, attempt);
            EXPECT_LE(name.size(), static_cast<size_t>(kMaxSpriteNameLength)) << name.c_str();
            EXPECT_TRUE(IsValidSpriteName(name)) << name.c_str();
            EXPECT_TRUE(Contains(name, "-20260102-030000")) << name.c_str();
        }
    }

    TEST(ArtGenSetTest, ActiveCountsAndPicks) {
        ArtGenSet set = MakeSet();
        EXPECT_FALSE(IsActive(set));
        EXPECT_EQ(CountJobs(set, ArtGenSetJobState::Done), 1);
        EXPECT_EQ(CountJobs(set, ArtGenSetJobState::Failed), 1);
        EXPECT_EQ(CountJobs(set, ArtGenSetJobState::Pending), 0);
        EXPECT_EQ(PickedCount(set), 1);

        set.jobs[1].state = ArtGenSetJobState::Pending;
        EXPECT_TRUE(IsActive(set));
        set.jobs[1].state = ArtGenSetJobState::Running;
        EXPECT_TRUE(IsActive(set));
        set.jobs[1].state = ArtGenSetJobState::Cancelled;
        EXPECT_FALSE(IsActive(set));
    }

    TEST(ArtGenSetTest, PickVariant) {
        ArtGenSet set = MakeSet();
        ArtGenSetJob& job = set.jobs[0];
        EXPECT_TRUE(PickVariant(job, 4242));
        EXPECT_EQ(job.pick, Optional<int64_t>(4242));
        EXPECT_FALSE(PickVariant(job, 1));
        EXPECT_EQ(job.pick, Optional<int64_t>(4242));
        EXPECT_EQ(Require(FindVariant(job, 4243)).seed, 4243);
        EXPECT_EQ(FindVariant(job, 5), nullptr);
    }

    TEST(ArtGenSetTest, LiveKeptAndAlternatives) {
        ArtGenSet set = MakeSet();
        EXPECT_TRUE(IsLive(set.jobs[0]));
        EXPECT_FALSE(IsLive(set.jobs[1]));
        EXPECT_EQ(CountLive(set), 1);
        EXPECT_EQ(CountKept(set), 0);
        EXPECT_EQ(AlternativesOf(set.jobs[0]), 1);
        EXPECT_EQ(AlternativesOf(set.jobs[1]), 0);

        set.jobs[0].accepted->kept = true;
        EXPECT_FALSE(IsLive(set.jobs[0]));
        EXPECT_EQ(CountLive(set), 0);
        EXPECT_EQ(CountKept(set), 1);

        set.jobs[0].pick.reset();
        EXPECT_EQ(AlternativesOf(set.jobs[0]), 2);
    }

    TEST(ArtGenSetTest, StatusOfARowSaysWhetherTheGameHoldsIt) {
        ArtGenSet set = MakeSet();
        ASSERT_TRUE(set.jobs[0].accepted.has_value());
        EXPECT_EQ(StatusOf(set.jobs[0], false), ArtGenRowStatus::Live);
        EXPECT_EQ(StatusOf(set.jobs[0], true), ArtGenRowStatus::Replaced);
        EXPECT_EQ(StatusOf(set.jobs[1], false), ArtGenRowStatus::NotInGame);
        EXPECT_EQ(StatusOf(set.jobs[1], true), ArtGenRowStatus::NotInGame);

        set.jobs[0].accepted->kept = true;
        EXPECT_EQ(StatusOf(set.jobs[0], false), ArtGenRowStatus::Kept);
        EXPECT_EQ(StatusOf(set.jobs[0], true), ArtGenRowStatus::Replaced);
    }

    TEST(ArtGenSetTest, FindJobByName) {
        ArtGenSet set = MakeSet();
        ASSERT_NE(FindJob(set, "black_knight"), nullptr);
        EXPECT_EQ(Require(FindJob(set, "black_knight")).subject, "a black knight");
        EXPECT_EQ(FindJob(set, "queen"), nullptr);
        const ArtGenSet& view = set;
        EXPECT_EQ(FindJob(view, "white_knight"), &set.jobs[0]);
    }

    TEST(ArtGenSetTest, KeepJobTrimsTheVariantsToThePick) {
        ArtGenSet set = MakeSet();
        ArtGenSetJob& job = set.jobs[0];
        ASSERT_TRUE(KeepJob(job, "2026-11-18T10:00:00Z"));
        EXPECT_TRUE(job.accepted->kept);
        EXPECT_EQ(job.accepted->date, "2026-11-18T10:00:00Z");
        ASSERT_EQ(job.variants.size(), 1u);
        EXPECT_EQ(job.variants[0].seed, 4243);
        EXPECT_EQ(job.pick, Optional<int64_t>(4243));

        const auto back = ReadText(ManifestOf(set));
        ASSERT_TRUE(back.has_value()) << back.error();
        EXPECT_EQ(back->jobs[0].variants.size(), 1u);
    }

    TEST(ArtGenSetTest, KeepJobRefusesWhatIsNotLive) {
        ArtGenSet set = MakeSet();
        EXPECT_FALSE(KeepJob(set.jobs[1], "d"));
        EXPECT_EQ(set.jobs[1].variants.size(), 0u);
        ASSERT_TRUE(KeepJob(set.jobs[0], "d1"));
        EXPECT_FALSE(KeepJob(set.jobs[0], "d2"));
        EXPECT_EQ(set.jobs[0].accepted->date, "d1");

        ArtGenSetJob picked = MakeSet().jobs[0];
        picked.accepted.reset();
        EXPECT_FALSE(KeepJob(picked, "d"));
        EXPECT_EQ(picked.variants.size(), 2u);
    }

    TEST(ArtGenSetTest, MoreRoundTripsWithAndWithout) {
        ArtGenSet set = MakeSet();
        const String plain = ManifestOf(set);
        const JsonDoc plainDoc{StringView(plain.c_str(), plain.size())};
        EXPECT_TRUE(MemberOf(ItemAt(MemberOf(plainDoc.Root(), "jobs"), 0), "more").IsNull()) << "the key is there, null";
        const auto readPlain = ReadText(plain);
        ASSERT_TRUE(readPlain.has_value()) << readPlain.error();
        EXPECT_FALSE(readPlain->jobs[0].more.has_value());

        set.jobs[0].state = ArtGenSetJobState::Pending;
        set.jobs[0].more = ArtGenSetMore{9000, 5};
        const String text = ManifestOf(set);
        const JsonDoc json{StringView(text.c_str(), text.size())};
        const JsonView more = MemberOf(ItemAt(MemberOf(json.Root(), "jobs"), 0), "more");
        EXPECT_EQ(IntOf(more, "seed"), Optional<int64_t>(9000));
        EXPECT_EQ(IntOf(more, "count"), Optional<int64_t>(5));
        const auto back = ReadText(text);
        ASSERT_TRUE(back.has_value()) << back.error();
        ASSERT_TRUE(back->jobs[0].more.has_value());
        EXPECT_EQ(back->jobs[0].more->seed, 9000);
        EXPECT_EQ(back->jobs[0].more->count, 5);
        EXPECT_EQ(ManifestOf(*back), text);
        EXPECT_FALSE(back->jobs[1].more.has_value());
    }

    TEST(ArtGenSetTest, AManifestWithoutMoreReadsAsNone) {
        const auto set = ReadText(kMinimalManifest);
        ASSERT_TRUE(set.has_value()) << set.error();
        EXPECT_FALSE(set->jobs[0].more.has_value());
    }

    TEST(ArtGenSetTest, ABadMoreIsAnErrorThatSaysWhere) {
        const struct {
            const char* more;
            const char* mentions;
        } cases[] = {
            {R"("two")", "must be an object or null"},
            {R"({"seed":5,"count":0})", "'count' must be 1 to 16"},
            {R"({"seed":5,"count":17})", "'count' must be 1 to 16"},
            {R"({"seed":-1,"count":2})", "'seed' must not be negative"},
            {R"({"seed":"x","count":2})", "'seed' must be an integer"},
            {R"({"seed":5})", "'count' must be an integer"},
        };
        for (const auto& item : cases) {
            const String error = ErrorOf(ReadText(JsonWith(kMinimalManifest, "/jobs/0/more", item.more)));
            EXPECT_TRUE(Contains(error, "jobs[0].more")) << item.more << " -> " << error;
            EXPECT_TRUE(Contains(error, item.mentions)) << item.more << " -> " << error;
        }
    }

    TEST(ArtGenSetTest, MoreBlockerSaysWhyItIsOff) {
        ArtGenSet set = MakeSet();
        // MakeSet: a live Done row and a Failed row
        EXPECT_EQ(ArtGenMoreBlocker(set, 1), nullptr);

        ArtGenSet active = MakeSet();
        active.jobs[1].state = ArtGenSetJobState::Running;
        ASSERT_NE(ArtGenMoreBlocker(active, 1), nullptr);
        EXPECT_TRUE(Contains(String(ArtGenMoreBlocker(active, 1)), "still running"));

        ArtGenSet kept = MakeSet();
        kept.jobs[0].accepted->kept = true;
        ASSERT_NE(ArtGenMoreBlocker(kept, 1), nullptr);
        EXPECT_TRUE(Contains(String(ArtGenMoreBlocker(kept, 1)), "kept"));

        ArtGenSet failedOnly = MakeSet();
        failedOnly.jobs[0].state = ArtGenSetJobState::Cancelled;
        EXPECT_NE(ArtGenMoreBlocker(failedOnly, 1), nullptr);

        // A row that cannot take the count is not runnable, so the button and the refusal agree
        ArtGenSet full = MakeSet();
        full.jobs[0].variants.clear();
        for (int64_t seed = 0; seed < kArtGenJobMaxVariants - 1; ++seed) {
            full.jobs[0].variants.push_back({seed, "a.png", "", "image"});
        }
        EXPECT_EQ(ArtGenMoreBlocker(full, 1), nullptr);
        ASSERT_NE(ArtGenMoreBlocker(full, 2), nullptr);
        EXPECT_TRUE(Contains(String(ArtGenMoreBlocker(full, 2)), "full"));
    }

    TEST(ArtGenSetTest, KeepBlockerIsOnlyForAnActiveSet) {
        ArtGenSet set = MakeSet();
        EXPECT_EQ(ArtGenKeepBlocker(set), nullptr);
        set.jobs[1].state = ArtGenSetJobState::Pending;
        ASSERT_NE(ArtGenKeepBlocker(set), nullptr);
        EXPECT_TRUE(Contains(String(ArtGenKeepBlocker(set)), "still running"));
    }

    TEST(ArtGenSetTest, MoreSkipReasons) {
        const ArtGenSet set = MakeSet();
        EXPECT_EQ(ArtGenMoreSkipReason(set.jobs[0], 1), nullptr);
        EXPECT_STREQ(ArtGenMoreSkipReason(set.jobs[1], 1), "failed");

        ArtGenSetJob job = set.jobs[0];
        job.state = ArtGenSetJobState::Cancelled;
        EXPECT_STREQ(ArtGenMoreSkipReason(job, 1), "cancelled");
        job.state = ArtGenSetJobState::Done;
        job.accepted->kept = true;
        EXPECT_STREQ(ArtGenMoreSkipReason(job, 1), "kept");

        job.accepted.reset();
        job.variants.clear();
        for (int64_t seed = 0; seed < kArtGenJobMaxVariants - 2; ++seed) {
            job.variants.push_back({seed, "a.png", "", "image"});
        }
        EXPECT_EQ(ArtGenMoreSkipReason(job, 2), nullptr);
        EXPECT_STREQ(ArtGenMoreSkipReason(job, 3), "full");
    }

    TEST(ArtGenSetTest, SeedRangeEdges) {
        ArtGenSetJob job;
        job.variants.push_back({100, "a.png", "", "image"});
        EXPECT_TRUE(ArtGenSeedRangeFree(job, 97, 3));    // 97, 98, 99: ends right before 100
        EXPECT_FALSE(ArtGenSeedRangeFree(job, 98, 3));   // 98, 99, 100: touches it
        EXPECT_FALSE(ArtGenSeedRangeFree(job, 100, 1));  // exactly the seed
        EXPECT_TRUE(ArtGenSeedRangeFree(job, 101, 4));   // starts right after it
        EXPECT_TRUE(ArtGenSeedRangeFree(ArtGenSetJob(), 0, kArtGenSetMaxCount));

        ArtGenSetJob extreme;
        extreme.variants.push_back({std::numeric_limits<int64_t>::max(), "a.png", "", "image"});
        EXPECT_TRUE(ArtGenSeedRangeFree(extreme, 0, 16));
        EXPECT_FALSE(ArtGenSeedRangeFree(extreme, std::numeric_limits<int64_t>::max() - 3, 16));
        ArtGenSetJob negative;
        negative.variants.push_back({-5, "a.png", "", "image"});
        EXPECT_TRUE(ArtGenSeedRangeFree(negative, 0, 16));
        EXPECT_FALSE(ArtGenSeedRangeFree(negative, -6, 2));
    }

    TEST(ArtGenSetTest, EndingAPlainJob) {
        ArtGenSetJob job;
        job.state = ArtGenSetJobState::Running;
        EndArtGenJob(job, ArtGenSetJobState::Failed, "boom");
        EXPECT_EQ(job.state, ArtGenSetJobState::Failed);
        EXPECT_EQ(job.error, "boom");

        EndArtGenJob(job, ArtGenSetJobState::Cancelled, "stopped");
        EXPECT_EQ(job.state, ArtGenSetJobState::Cancelled);
        EXPECT_EQ(job.error, "stopped");

        EndArtGenJob(job, ArtGenSetJobState::Done, "ignored");
        EXPECT_EQ(job.state, ArtGenSetJobState::Done);
        EXPECT_TRUE(job.error.empty());
    }

    TEST(ArtGenSetTest, EndingAMoreRunNeverLosesTheJobsWork) {
        for (const ArtGenSetJobState ended : {ArtGenSetJobState::Failed, ArtGenSetJobState::Cancelled}) {
            ArtGenSetJob job = MakeSet().jobs[0];
            job.state = ArtGenSetJobState::Running;
            job.more = ArtGenSetMore{900, 2};
            EndArtGenJob(job, ended, "the service was stopped");
            EXPECT_EQ(job.state, ArtGenSetJobState::Done);
            EXPECT_EQ(job.error, "the service was stopped");
            EXPECT_FALSE(job.more.has_value());
            EXPECT_EQ(job.variants.size(), 2u);
            EXPECT_EQ(job.pick, Optional<int64_t>(4243));
            ASSERT_TRUE(job.accepted.has_value());
            EXPECT_FALSE(job.accepted->kept);
        }

        ArtGenSetJob done = MakeSet().jobs[0];
        done.state = ArtGenSetJobState::Running;
        done.more = ArtGenSetMore{900, 2};
        done.error = "an old note";
        EndArtGenJob(done, ArtGenSetJobState::Done, "");
        EXPECT_EQ(done.state, ArtGenSetJobState::Done);
        EXPECT_TRUE(done.error.empty());
        EXPECT_FALSE(done.more.has_value());
    }

}  // namespace BECore::Tests
