#include <BECore/File/File.h>
#include <BECore/Scenario/ScenarioPicture.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/SDLScreenshot.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 10;

        /// A grey square whose first @p changed pixels of the top row differ from it by @p by
        Vector<uint8_t> Png(uint32_t changed = 0, uint8_t by = 0, uint32_t side = kSide) {
            PixelBuffer image{side, side, Vector<uint8_t>(static_cast<size_t>(side) * side * 4, 100)};
            for (uint32_t x = 0; x < changed; ++x) {
                image.rgba[static_cast<size_t>(x) * 4] = static_cast<uint8_t>(100 + by);
            }
            const auto png = MakeScenarioPictureCodec().encodePng(image);
            EXPECT_TRUE(png.has_value());
            return png ? *png : Vector<uint8_t>();
        }

        class ScenarioPictureTest : public ::testing::Test {
        protected:
            void SetUp() override {
                files.reference = folder.PathOf("reference.png");
                files.updatedPath = folder.PathOf("updated.png");
                files.actualPath = folder.PathOf("actual.png");
                files.diffPath = folder.PathOf("diff.png");
                Write(files.reference, Png());
            }

            static void Write(const String& path, const Vector<uint8_t>& bytes) {
                ASSERT_TRUE(WriteFileAtomically(path, Span<const uint8_t>(bytes.data(), bytes.size())).has_value());
            }

            ScenarioReferenceResult Check(const Vector<uint8_t>& actual, bool update = false) {
                return CheckScenarioReference(MakeScenarioPictureCodec(), spec, files, {actual.data(), actual.size()}, update);
            }

            TestTempFolder folder{"ScenarioPictureTest"};
            ScenarioReference spec{.png = "reference.png"};
            ScenarioReferenceFiles files;
        };

    }  // namespace

    TEST_F(ScenarioPictureTest, APixelIsChangedAboveTheThresholdAndTheShareDecides) {
        spec.threshold = 5;
        EXPECT_TRUE(Check(Png(3, 5)).check.ok);
        EXPECT_FALSE(Check(Png(3, 6)).check.ok);
        spec.maxShare = 0.03;
        EXPECT_TRUE(Check(Png(3, 6)).check.ok);
        EXPECT_FALSE(Check(Png(4, 6)).check.ok);
    }

    TEST_F(ScenarioPictureTest, AFailureSaysTheBoxAndWritesTheDifferenceMap) {
        const ScenarioReferenceResult result = Check(Png(3, 50));

        ASSERT_FALSE(result.check.ok);
        EXPECT_NE(result.check.actual.find("3 of 100 px"), String::npos) << result.check.actual.c_str();
        EXPECT_NE(result.check.actual.find("box [0,0,2,0]"), String::npos) << result.check.actual.c_str();
        EXPECT_TRUE(GetFileInfo(files.diffPath).has_value());
    }

    TEST_F(ScenarioPictureTest, OnlyTheRegionIsComparedAndItHasToBeInside) {
        spec.region = Array<int64_t, 4>{3, 0, 9, 9};
        EXPECT_TRUE(Check(Png(3, 50)).check.ok);
        EXPECT_FALSE(Check(Png(4, 50)).check.ok);
        spec.region = Array<int64_t, 4>{0, 0, 10, 9};
        EXPECT_NE(Check(Png()).check.actual.find("not inside"), String::npos);
    }

    TEST_F(ScenarioPictureTest, AnotherSizeAndAMissingReferenceFail) {
        EXPECT_NE(Check(Png(0, 0, kSide + 1)).check.actual.find("size 11x11, the reference is 10x10"), String::npos);
        files.reference.clear();
        EXPECT_FALSE(Check(Png()).check.ok);
    }

    TEST_F(ScenarioPictureTest, AnUpdateWritesAChangedOrMissingReferenceOnly) {
        const ScenarioReferenceResult same = Check(Png(), true);
        EXPECT_TRUE(same.check.ok);
        EXPECT_FALSE(same.updated);

        const ScenarioReferenceResult changed = Check(Png(1, 1), true);
        EXPECT_TRUE(changed.check.ok);
        EXPECT_TRUE(changed.updated);
        files.reference = files.updatedPath;
        EXPECT_TRUE(Check(Png(1, 1)).check.ok);
    }

    TEST_F(ScenarioPictureTest, ANewRunRemovesTheOldestRunFoldersAndNothingElse) {
        const Path base = folder.Root() / "runs";
        const Path outside = folder.Root() / "outside";
        WriteFile(outside / "kept.txt", "x");
        constexpr size_t kOld = kKeptScenarioPictureRuns + 2;
        const auto runOf = [&base](size_t age) { return base / "run{}"_format(age).c_str(); };
        for (size_t age = 0; age < kOld; ++age) {
            WriteFile(runOf(age) / "walk/line1.png", "x");
            SetWriteTime(runOf(age), -std::chrono::hours(age + 1));
        }
        WriteFile(base / "note.txt", "x");
        CreateSymlink(base / "link", outside);

        ScenarioPictureStore store;
        EXPECT_FALSE(store.RunFolder(base.View()).empty());

        for (size_t age = 0; age < kOld; ++age) {
            // One place is left for the run under way
            EXPECT_EQ(PathExists(runOf(age)), age + 1 < kKeptScenarioPictureRuns) << age;
        }
        EXPECT_TRUE(PathExists(base / "note.txt"));
        EXPECT_TRUE(PathExists(base / "link"));
        EXPECT_TRUE(PathExists(outside / "kept.txt"));
    }

    TEST_F(ScenarioPictureTest, PastTheByteCapOfARunAPictureIsComparedAndNotWritten) {
        const Vector<uint8_t> picture = Png(3, 50);
        ScenarioPictureStore store(picture.size());
        const String first = folder.PathOf("first.png");
        EXPECT_TRUE(store.Write(first, {picture.data(), picture.size()}));
        EXPECT_FALSE(store.Write(files.actualPath, {picture.data(), picture.size()}));
        EXPECT_FALSE(PathExists(Path(files.actualPath)));

        files.store = &store;
        EXPECT_FALSE(Check(picture).check.ok);
        EXPECT_FALSE(PathExists(Path(files.diffPath)));

        store.Reset();
        EXPECT_TRUE(store.Write(files.actualPath, {picture.data(), picture.size()}));
    }

    TEST_F(ScenarioPictureTest, AFileThatIsReplacedIsChargedOnce) {
        const Vector<uint8_t> picture = Png(3, 50);
        ScenarioPictureStore store(picture.size());
        EXPECT_TRUE(store.Write(files.actualPath, {picture.data(), picture.size()}));
        EXPECT_TRUE(store.Write(files.actualPath, {picture.data(), picture.size()}));
        EXPECT_FALSE(store.Write(folder.PathOf("other.png"), {picture.data(), picture.size()}));
    }

}  // namespace BECore::Tests
