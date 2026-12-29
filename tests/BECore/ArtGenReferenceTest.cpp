#include <BECore/Control/JsonWriter.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Widgets/ArtGen/Reference/ArtGenReference.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kReferenceText = R"({"image":"assets/artgen/rook.png","mode":"init","weight":0.4})";

        String ErrorOf(StringView text) {
            const auto read = ReadArtGenReference(JsonDoc(text));
            return read ? String() : read.error();
        }

        String ReferenceText(const ArtGenReference& reference) {
            String text;
            JsonWriter writer(text);
            WriteArtGenReference(writer, reference);
            return text;
        }

    }  // namespace

    TEST(ArtGenReferenceTest, APresetsPictureIsInsideTheAppByARelativeOrAnAbsolutePath) {
        const TestTempFolder app{"artgen_reference_app"};
        const TestTempFolder other{"artgen_reference_other"};
        const String inside = String((app.Root() / "assets" / "a.png").View());
        const String outside = String((other.Root() / "a.png").View());

        ArtGenReference reference{String("style"), String("assets/a.png")};
        reference.moreImages = {inside};
        EXPECT_FALSE(ArtGenReferenceOutside(app.Root().View(), reference).has_value());

        for (const String& image :
             {outside, Format("{}/../a.png", app.Root().View()), String("../a.png"), String("assets//a.png"), String("assets\\a.png"), String("/a.png"), String("//host/share/a.png")}) {
            reference.moreImages = {inside, image};
            EXPECT_EQ(ArtGenReferenceOutside(app.Root().View(), reference), Optional<StringView>(StringView(image))) << image.c_str();
        }
        reference.image = outside;
        reference.moreImages.clear();
        EXPECT_EQ(ArtGenReferenceOutside(app.Root().View(), reference), Optional<StringView>(StringView(outside)));
    }

    TEST(ArtGenReferenceTest, AReferenceReadFromJsonWritesBackTheSame) {
        const auto read = ReadArtGenReference(JsonDoc(kReferenceText));
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(read->mode, "init");
        EXPECT_EQ(read->image, "assets/artgen/rook.png");
        EXPECT_EQ(read->weight, Optional<double>(0.4));
        EXPECT_EQ(ReferenceText(*read), String(kReferenceText));
    }

    TEST(ArtGenReferenceTest, AMissingOrNullWeightIsLeftOutOfTheJson) {
        auto read = ReadArtGenReference(JsonDoc(R"({"image":"a.png","mode":"style"})"));
        ASSERT_TRUE(read.has_value());
        EXPECT_FALSE(read->weight.has_value());
        EXPECT_EQ(ReferenceText(*read), R"({"image":"a.png","mode":"style"})");

        read = ReadArtGenReference(JsonDoc(R"({"image":"a.png","mode":"style","weight":null})"));
        ASSERT_TRUE(read.has_value());
        EXPECT_FALSE(read->weight.has_value());
    }

    TEST(ArtGenReferenceTest, AnIntegerWeightIsANumber) {
        const auto read = ReadArtGenReference(JsonDoc(R"({"image":"a.png","mode":"init","weight":1})"));
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(read->weight, Optional<double>(1.0));
        EXPECT_EQ(ReferenceText(*read), R"({"image":"a.png","mode":"init","weight":1.0})");
    }

    TEST(ArtGenReferenceTest, TheTextOfAStringIsEscapedAndDecoded) {
        const auto read = ReadArtGenReference(JsonDoc(R"({"image":"a \"b\"\\c.png","mode":"init"})"));
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(read->image, "a \"b\"\\c.png");
        EXPECT_EQ(ReferenceText(*read), R"({"image":"a \"b\"\\c.png","mode":"init"})");
    }

    TEST(ArtGenReferenceTest, TheFurtherPicturesAreReadAndWrittenInTheirOrder) {
        constexpr StringView kText = R"({"image":"a.png","mode":"style","moreImages":["c.png","b.png"],"weight":0.5})";
        const auto read = ReadArtGenReference(JsonDoc(kText));
        ASSERT_TRUE(read.has_value()) << read.error().c_str();
        ASSERT_EQ(read->moreImages.size(), 2u);
        EXPECT_EQ(read->moreImages[0], "c.png");
        EXPECT_EQ(read->moreImages[1], "b.png");
        EXPECT_EQ(ReferenceText(*read), String(kText));
    }

    TEST(ArtGenReferenceTest, AnEmptyOrNullListOfFurtherPicturesIsLeftOutOfTheJson) {
        for (const StringView text : {StringView(R"({"image":"a.png","mode":"style","moreImages":[]})"), StringView(R"({"image":"a.png","mode":"style","moreImages":null})")}) {
            const auto read = ReadArtGenReference(JsonDoc(text));
            ASSERT_TRUE(read.has_value()) << read.error().c_str();
            EXPECT_TRUE(read->moreImages.empty());
            EXPECT_EQ(ReferenceText(*read), R"({"image":"a.png","mode":"style"})");
        }
    }

    TEST(ArtGenReferenceTest, AnotherModeDropsTheWeightAndTheFurtherPicturesAStyleDoesNotShare) {
        const ArtGenReference style{"style", "a.png", 0.5, {"b.png"}};
        const ArtGenReference init = ArtGenReferenceWithMode(style, "init");
        EXPECT_EQ(init, (ArtGenReference{"init", "a.png", {}, {}}));
        const ArtGenReference back = ArtGenReferenceWithMode(style, kArtGenReferenceStyleMode);
        EXPECT_EQ(back.moreImages, style.moreImages);
        EXPECT_FALSE(back.weight.has_value());
    }

    TEST(ArtGenReferenceTest, ShapeErrorsNameTheKey) {
        EXPECT_NE(ErrorOf("[]").find("'reference' must be an object"), String::npos);
        EXPECT_NE(ErrorOf("{}").find("reference.mode"), String::npos);

        EXPECT_NE(ErrorOf(R"({"image":"a.png","mode":3})").find("reference.mode"), String::npos);
        EXPECT_NE(ErrorOf(R"({"image":"a.png","mode":""})").find("reference.mode"), String::npos);

        EXPECT_NE(ErrorOf(R"({"mode":"init"})").find("reference.image"), String::npos);
        EXPECT_NE(ErrorOf(R"({"image":"","mode":"init"})").find("reference.image"), String::npos);
        EXPECT_NE(ErrorOf(R"({"image":7,"mode":"init"})").find("reference.image"), String::npos);

        EXPECT_NE(ErrorOf(R"({"image":"a.png","mode":"init","weight":"x"})").find("reference.weight"), String::npos);
        EXPECT_NE(ErrorOf(R"({"image":"a.png","mode":"init","weight":1e999})").find("reference.weight"), String::npos) << "a number that is not finite";

        for (const char* list : {R"("b.png")", "{}", R"([""])", R"(["b.png",3])", "[null]"}) {
            const String text = Format(R"({{"image":"a.png","mode":"style","moreImages":{}}})", list);
            EXPECT_NE(ErrorOf(StringView(text)).find("reference.moreImages"), String::npos) << list;
        }
    }

    TEST(ArtGenReferenceTest, TheServiceNotTheShapeCheckJudgesTheModeAndTheRange) {
        EXPECT_TRUE(ReadArtGenReference(JsonDoc(R"({"image":"a.png","mode":"style","weight":7.5})")).has_value());
    }

    TEST(ArtGenReferenceTest, AFileInsideTheGameRootIsRelativeWithSlashes) {
        const auto reference = ArtGenReferenceOfFile("D:/Games/Chess", "D:/Games/Chess/artgen/out/set/rook/x_123.png");
        EXPECT_EQ(reference.mode, "init");
        EXPECT_EQ(reference.image, "artgen/out/set/rook/x_123.png");
        EXPECT_FALSE(reference.weight.has_value());
    }

    TEST(ArtGenReferenceTest, BackslashesOfAWindowsPathAreTurned) {
        EXPECT_EQ(ArtGenReferenceOfFile("D:\\Games\\Chess\\", "D:\\Games\\Chess\\artgen\\out\\x.png").image, "artgen/out/x.png");
        EXPECT_EQ(ArtGenReferenceOfFile("D:\\Games\\Chess", "E:\\Pictures\\a b.png").image, "E:/Pictures/a b.png");
    }

    TEST(ArtGenReferenceTest, AFileOutsideTheGameRootStaysAbsolute) {
        EXPECT_EQ(ArtGenReferenceOfFile("/home/u/Chess", "/home/u/Chess2/x.png").image, "/home/u/Chess2/x.png");
        EXPECT_EQ(ArtGenReferenceOfFile("/home/u/Chess", "/tmp/x.png").image, "/tmp/x.png");
        EXPECT_EQ(ArtGenReferenceOfFile("", "/tmp/x.png").image, "/tmp/x.png");
        EXPECT_EQ(ArtGenReferenceOfFile("/home/u/Chess", "/home/u/Chess").image, "/home/u/Chess");
    }

    TEST(ArtGenReferenceTest, AParentStepKeepsThePathAbsolute) {
        EXPECT_EQ(ArtGenReferenceOfFile("/home/u/Chess", "/home/u/Chess/a/../../x.png").image, "/home/u/Chess/a/../../x.png");
    }

    TEST(ArtGenReferenceTest, TheBuildersTakeTheModeAndDefaultToInit) {
        EXPECT_EQ(ArtGenReferenceOfFile("/g/Chess", "/g/Chess/a.png", "structure").mode, "structure");
        EXPECT_EQ(ArtGenReferenceOfFile("/g/Chess", "/g/Chess/a.png", "structure").image, "a.png");
        EXPECT_EQ(ArtGenReferenceOfFile("/g/Chess", "/g/Chess/a.png").mode, "init");
        EXPECT_EQ(ArtGenReferenceOfSprite("rook", "structure").mode, "structure");
        EXPECT_EQ(ArtGenReferenceOfSprite("rook", "structure").image, "assets/artgen/rook.png");
        EXPECT_EQ(ArtGenReferenceOfSprite("rook").mode, "init");
        EXPECT_FALSE(ArtGenReferenceOfSprite("rook").weight.has_value());
    }

    TEST(ArtGenReferenceTest, ATypedPathWithNothingInItIsNone) {
        EXPECT_FALSE(ArtGenReferenceOfTypedPath("/g/Chess", "", "structure").has_value());
        EXPECT_FALSE(ArtGenReferenceOfTypedPath("/g/Chess", "  \t ", "structure").has_value());
        EXPECT_FALSE(ArtGenReferenceOfTypedPath("/g/Chess", " \"\" ", "structure").has_value());
    }

    TEST(ArtGenReferenceTest, ATypedPathLosesTheSpacesAndTheQuotesAPasteAdds) {
        const auto quoted = ArtGenReferenceOfTypedPath("/g/Chess", "  \"/tmp/a b.png\"  ", "structure");
        ASSERT_TRUE(quoted.has_value());
        EXPECT_EQ(quoted->mode, "structure");
        EXPECT_EQ(quoted->image, "/tmp/a b.png");
        EXPECT_FALSE(quoted->weight.has_value());
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("/g/Chess", "'sketch.png'", "structure")).image, "sketch.png");
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("/g/Chess", " \" sketch.png \" ", "structure")).image, "sketch.png");
    }

    TEST(ArtGenReferenceTest, ATypedAbsolutePathInsideTheGameRootBecomesRelativeAndOutsideStaysAbsolute) {
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("D:\\Games\\Chess", "D:\\Games\\Chess\\sketches\\rook.png", "structure")).image, "sketches/rook.png");
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("/g/Chess", "/g/Chess/sketches/rook.png", "structure")).image, "sketches/rook.png");
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("/g/Chess", "/tmp/rook.png", "structure")).image, "/tmp/rook.png");
    }

    TEST(ArtGenReferenceTest, ATypedRelativePathStaysRelativeWithItsParentStepsAndOnlyItsBackslashesAreTurned) {
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("/g/Chess", "sketches/rook.png", "structure")).image, "sketches/rook.png");
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("/g/Chess", "../elsewhere/rook.png", "structure")).image, "../elsewhere/rook.png");
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("D:\\Games\\Chess", "assets\\sketch.png", "init")).image, "assets/sketch.png");
        EXPECT_EQ(Require(ArtGenReferenceOfTypedPath("", "rook.png", "style")).mode, "style");
    }

    TEST(ArtGenReferenceTest, OnlyAPictureOfAVariantCanBeAReference) {
        const auto image = ArtGenReferenceOfVariant("/g/Chess", "image", "/g/Chess/artgen/out/x_1.png");
        ASSERT_TRUE(image.has_value());
        EXPECT_EQ(image->mode, "init");
        EXPECT_EQ(image->image, "artgen/out/x_1.png");
        EXPECT_FALSE(ArtGenReferenceOfVariant("/g/Chess", "audio", "/g/Chess/artgen/out/x_1.flac").has_value());
        EXPECT_FALSE(ArtGenReferenceOfVariant("/g/Chess", "image", "").has_value());
    }

    TEST(ArtGenReferenceTest, TheFilePathIsUnderTheGameRootUnlessAbsolute) {
        EXPECT_EQ(ArtGenReferenceFilePath("/g/Chess", "assets/artgen/rook.png"), "/g/Chess/assets/artgen/rook.png");
        EXPECT_EQ(ArtGenReferenceFilePath("D:\\g\\Chess\\", "artgen/out/x.png"), "D:/g/Chess/artgen/out/x.png");
        EXPECT_EQ(ArtGenReferenceFilePath("/g/Chess", "/tmp/x.png"), "/tmp/x.png");
        EXPECT_EQ(ArtGenReferenceFilePath("/g/Chess", "E:/Pictures/x.png"), "E:/Pictures/x.png");
        EXPECT_EQ(ArtGenReferenceFilePath("", "assets/x.png"), "assets/x.png");
    }

    TEST(ArtGenReferenceTest, TheSlotShowsTheNameOfTheFile) {
        EXPECT_EQ(ArtGenReferenceFileName("assets/artgen/rook.png"), "rook.png");
        EXPECT_EQ(ArtGenReferenceFileName("E:\\Pictures\\a b.png"), "a b.png");
        EXPECT_EQ(ArtGenReferenceFileName("x.png"), "x.png");
    }

    TEST(ArtGenReferenceTest, EveryModeIsLookedUpByItsKeyAndNoKeyIsTwice) {
        for (const ArtGenReferenceModeRow& row : kArtGenReferenceModes) {
            EXPECT_EQ(&ArtGenReferenceModeOf(row.mode), &row) << row.mode.data();
        }
    }

    TEST(ArtGenReferenceTest, AnUnknownModeGetsTheFirstRow) {
        EXPECT_EQ(&ArtGenReferenceModeOf("depth"), &kArtGenReferenceModes[0]);
        EXPECT_EQ(&ArtGenReferenceModeOf(""), &kArtGenReferenceModes[0]);
        EXPECT_DOUBLE_EQ(ArtGenReferenceDefaultWeight("depth"), kArtGenReferenceModes[0].defaultWeight);
    }

    TEST(ArtGenReferenceTest, AnEditOfTheControlsIsTheMovedModeOrElseTheClampedWeight) {
        const ArtGenReference reference{String("init"), String("assets/artgen/rook.png"), 0.4, {}};
        const int32_t init = ArtGenReferenceModeIndexOf("init");
        const int32_t style = ArtGenReferenceModeIndexOf("style");
        const ArtGenReferenceControls shown{init, 0.4f};

        EXPECT_FALSE(ArtGenReferenceWithEdit(reference, shown, shown));
        EXPECT_FALSE(ArtGenReferenceWithEdit(reference, {-1, 0.4f}, shown));

        const auto moded = ArtGenReferenceWithEdit(reference, {style, 0.9f}, shown);
        ASSERT_TRUE(moded);
        EXPECT_EQ(moded->mode, String("style"));
        EXPECT_FALSE(moded->weight);

        const auto weighed = ArtGenReferenceWithEdit(reference, {init, 5.0f}, shown);
        ASSERT_TRUE(weighed);
        EXPECT_EQ(weighed->mode, String("init"));
        ASSERT_TRUE(weighed->weight);
        EXPECT_EQ(*weighed->weight, static_cast<double>(ArtGenReferenceModeOf("init").maxWeight));
    }

}  // namespace BECore::Tests
