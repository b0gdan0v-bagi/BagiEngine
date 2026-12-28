#include <BECore/Renderer/Render3D/EnvironmentTexture.h>
#include <Common/EngineEnvironment.h>
#include <Common/EnvironmentFiles.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class EnvironmentTextureTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            /// The source named by a path in the folder; its `.env` is written when @p env is given
            PoolString SourcePath(const Vector<uint8_t>* env, const char* name = "sky.hdr") {
                const String source = _folder.PathOf(name);
                if (env != nullptr) {
                    WriteFile(Path(source + ".env"), StringView(reinterpret_cast<const char*>(env->data()), env->size()));
                }
                return PoolString::Intern(source);
            }

            RecordingRenderer _renderer;
            TestTempFolder _folder{"EnvironmentTexture"};
            ScopedContentMount _content{_folder.Root()};
        };

        void ExpectErrorNames(const std::expected<Environment3D, String>& loaded, PoolString path, StringView more) {
            ASSERT_FALSE(loaded.has_value());
            EXPECT_NE(loaded.error().find(String(path.ToStringView())), String::npos) << loaded.error().c_str();
            EXPECT_NE(loaded.error().find(String(more)), String::npos) << loaded.error().c_str();
        }

    }  // namespace

    TEST_F(EnvironmentTextureTest, ACookedFileGivesItsTextureIrradianceAndLevelCountAndTheDefaultsOfTheRest) {
        const Vector<uint8_t> file = MakeEnvironmentFileBytes();
        const std::expected<EnvironmentData, String> data = ReadEnvironmentFile({file.data(), file.size()});
        ASSERT_TRUE(data.has_value());

        const auto loaded = LoadEnvironmentTexture(_renderer, SourcePath(&file));

        ASSERT_TRUE(loaded.has_value()) << loaded.error().c_str();
        ASSERT_NE(loaded->specular, nullptr);
        EXPECT_EQ(loaded->specular->GetWidth(), static_cast<float>(kEnvironmentFileWidth));
        EXPECT_EQ(loaded->levelCount, kEnvironmentFileLevels);
        EXPECT_EQ(loaded->irradiance, data->irradiance);
        EXPECT_EQ(loaded->intensity, Environment3D{}.intensity);
        EXPECT_EQ(loaded->yawRadians, 0.0f);
    }

    TEST_F(EnvironmentTextureTest, AMissingCookedFileNamesTheFileAndTheCook) {
        const PoolString path = SourcePath(nullptr);

        const auto loaded = LoadEnvironmentTexture(_renderer, path);

        ExpectErrorNames(loaded, path, "BagiTextureCook");
        EXPECT_NE(loaded.error().find("sky.hdr.env"), String::npos) << loaded.error().c_str();
    }

    TEST_F(EnvironmentTextureTest, AFileTheReaderRefusesAndAPathThatIsNoFileEachGiveAnErrorWithThePath) {
        Vector<uint8_t> file = MakeEnvironmentFileBytes();
        file[file.size() / 2] ^= 0xFF;  // the digest no longer fits
        ExpectErrorNames(LoadEnvironmentTexture(_renderer, SourcePath(&file)), SourcePath(&file), "refused");

        TestTempFolder folder("EnvironmentTextureDir");
        const ScopedContentMount mount(folder.Root());
        const String source = folder.PathOf("dir.hdr");
        MakeDirectory(Path(source + ".env"));
        ExpectErrorNames(LoadEnvironmentTexture(_renderer, PoolString::Intern(source)), PoolString::Intern(source), "cannot be read");
    }

    TEST_F(EnvironmentTextureTest, TwoSkiesBecomeOneTextureOfTwiceTheHeightWithTheIrradianceOfEach) {
        const Vector<uint8_t> day = MakeEnvironmentFileBytes();
        const Vector<uint8_t> dusk = MakeEnvironmentFileBytes({0.9f, 0.4f, 0.1f}, {0.05f, 0.02f, 0.02f});
        const std::expected<EnvironmentData, String> first = ReadEnvironmentFile({day.data(), day.size()});
        const std::expected<EnvironmentData, String> second = ReadEnvironmentFile({dusk.data(), dusk.size()});
        ASSERT_TRUE(first.has_value() && second.has_value());

        const auto loaded = LoadEnvironmentPairTexture(_renderer, SourcePath(&day), SourcePath(&dusk, "dusk.hdr"));

        ASSERT_TRUE(loaded.has_value()) << loaded.error().c_str();
        ASSERT_NE(loaded->specular, nullptr);
        EXPECT_EQ(_renderer.texturesCreated, 1u);
        EXPECT_EQ(loaded->specular->GetWidth(), static_cast<float>(kEnvironmentFileWidth));
        EXPECT_EQ(loaded->specular->GetHeight(), static_cast<float>(2 * kEnvironmentFileHeight));
        EXPECT_EQ(loaded->levelCount, kEnvironmentFileLevels);
        EXPECT_EQ(loaded->irradiance, first->irradiance);
        ASSERT_TRUE(loaded->blend.has_value());
        EXPECT_EQ(loaded->blend->irradiance, second->irradiance);
        EXPECT_NE(loaded->blend->irradiance, loaded->irradiance);
        EXPECT_EQ(loaded->blend->weight, 0.0f);
    }

    TEST_F(EnvironmentTextureTest, ASecondSkyThatFailsGivesNoPairAndAnErrorThatNamesIt) {
        const Vector<uint8_t> day = MakeEnvironmentFileBytes();
        const PoolString first = SourcePath(&day);

        const PoolString missing = SourcePath(nullptr, "missing.hdr");
        ExpectErrorNames(LoadEnvironmentPairTexture(_renderer, first, missing), missing, "BagiTextureCook");

        Vector<uint8_t> damaged = day;
        damaged[damaged.size() / 2] ^= 0xFF;
        const PoolString refused = SourcePath(&damaged, "damaged.hdr");
        ExpectErrorNames(LoadEnvironmentPairTexture(_renderer, first, refused), refused, "refused");
        EXPECT_EQ(_renderer.texturesCreated, 0u);
    }

    TEST_F(EnvironmentTextureTest, ARendererThatMakesNoTextureIsNamed) {
        class NoHdrRenderer : public RecordingRenderer {
        public:
            IntrusivePtr<ITexture> CreateHdrTexture(const HdrImage&) override {
                return {};
            }
        } renderer;
        const Vector<uint8_t> file = MakeEnvironmentFileBytes();

        const PoolString path = SourcePath(&file);
        ExpectErrorNames(LoadEnvironmentTexture(renderer, path), path, "made no texture");
    }

}  // namespace BECore::Tests
