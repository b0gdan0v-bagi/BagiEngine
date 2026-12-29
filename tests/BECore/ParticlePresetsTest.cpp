// The particle presets (ParticleEditor/ParticlePresets): the two files on disk, the game's entry over the engine's, the save by name, and the four the engine ships.

#include <BECore/Cook/EditableConfigs.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Particles/ParticleSimulation.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ParticleEditor/ParticlePresets.h>
#include <Widgets/ParticleEditor/ParticlePresetsFile.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kEngineFile = "ParticlePresets.xml";
        constexpr StringView kAppFile = "AppParticlePresets.xml";

        constexpr float kStep = 1.0f / 60.0f;
        constexpr int32_t kStepsPerSecond = 60;

        String PresetFile(StringView presets) {
            return Format("<root><presets>{}</presets></root>", presets);
        }

        String Preset(StringView name, uint32_t seed) {
            return Format("<preset name=\"{}\"><effect seed=\"{}\"/></preset>", name, seed);
        }

        String SaveEffect(const ParticleEffect& effect) {
            XmlSerializer serializer;
            if (serializer.BeginObject("effect")) {
                effect.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.SaveToString();
        }

        /// Every field away from its default, the flipbook and the curves included
        ParticleEffect MakeChangedEffect() {
            ParticleEffect effect;
            effect.looping = true;
            effect.rate = 45.5f;
            effect.burstCount = 7;
            effect.maxParticles = 512;
            effect.seed = 987654321u;
            effect.lifetimeMin = 0.25f;
            effect.lifetimeMax = 1.75f;
            effect.shape = ParticleShape::Circle;
            effect.shapeRadius = 12.5f;
            effect.speedMin = 10.0f;
            effect.speedMax = 250.0f;
            effect.direction = 270.0f;
            effect.spread = 45.0f;
            effect.gravityX = -3.5f;
            effect.gravityY = 400.0f;
            effect.size = ParticleCurve(16.0f, 2.0f, EaseType::QuadOut);
            effect.sizeJitter = 0.25f;
            effect.rotation = ParticleCurve(-90.0f, 180.0f, EaseType::SineInOut);
            effect.rotationJitter = 30.0f;
            effect.color.from = Color(255, 200, 50, 255);
            effect.color.to = Color(200, 20, 10, 0);
            effect.color.ease = EaseType::CubicIn;
            effect.spriteId = "Spark"_intern;
            effect.texturePath = "assets/spark.png"_intern;
            effect.flipbook.columns = 4;
            effect.flipbook.rows = 2;
            effect.flipbook.frames = 7;
            effect.flipbook.mode = ParticleFlipbookMode::Loop;
            effect.flipbook.fps = 24.0f;
            effect.flipbook.randomStart = true;
            effect.blend = BlendMode::Add;
            effect.frameClass = ParticleFrameClass::DecorativeLoop;
            return effect;
        }

        const ParticlePresetListing* FindListing(const ParticlePresets& presets, StringView name) {
            for (const ParticlePresetListing& listing : presets.List()) {
                if (listing.name == name) {
                    return &listing;
                }
            }
            return nullptr;
        }

        class ParticlePresetsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeDirectory(_engine / "config");
                MakeDirectory(_game / "config");
                _files.AddContentRoot(_engine);
                _files.AddContentRoot(_game);
            }

            [[nodiscard]] Path EngineFile() const {
                return _engine / "config" / kEngineFile;
            }

            [[nodiscard]] Path GameFile() const {
                return _game / "config" / kAppFile;
            }

            /// The library over the layers as they are now
            [[nodiscard]] ParticlePresets Load() {
                _files.Initialize();
                ParticlePresets presets(_files);
                presets.Reload();
                return presets;
            }

            TestTempFolder _folder{"ParticlePresets"};
            Path _engine{_folder.PathOf("engine")};
            Path _game{_folder.PathOf("game")};
            FileSystem _files;
        };

    }  // namespace

    TEST_F(ParticlePresetsTest, TheGameFileAddsAPresetAndOverridesOneByName) {
        WriteFile(EngineFile(), PresetFile(Preset("Alpha", 1) + Preset("Beta", 2)));
        WriteFile(GameFile(), PresetFile(Preset("Beta", 20) + Preset("Gamma", 30)));
        const ParticlePresets presets = Load();

        ASSERT_EQ(presets.List().size(), 3u);
        EXPECT_EQ(presets.List()[0].name, "Alpha");
        EXPECT_EQ(presets.List()[0].origin, ParticlePresetOrigin::Engine);
        EXPECT_EQ(presets.List()[1].name, "Beta");
        EXPECT_EQ(presets.List()[1].origin, ParticlePresetOrigin::App);
        EXPECT_EQ(presets.List()[2].name, "Gamma");
        EXPECT_EQ(presets.List()[2].origin, ParticlePresetOrigin::App);
        ASSERT_NE(presets.Find("Beta"), nullptr);
        EXPECT_EQ(presets.Find("Beta")->seed, 20u);
        EXPECT_EQ(presets.Find("Alpha")->seed, 1u);
        EXPECT_EQ(presets.OriginOf("Beta"), ParticlePresetOrigin::App);
        EXPECT_EQ(presets.Find("Missing"), nullptr);
        EXPECT_FALSE(presets.OriginOf("Missing").has_value());
    }

    TEST_F(ParticlePresetsTest, MissingFilesAreNoErrorAndNoWord) {
        const LogRecorder log;
        const ParticlePresets presets = Load();
        LogEvent::Flush();

        EXPECT_TRUE(presets.List().empty());
        EXPECT_EQ(log.Count(LogLevel::Warning, {"ParticlePresets"}), 0u);
    }

    TEST_F(ParticlePresetsTest, SaveAsKeepsEveryFieldAndSortsByName) {
        ParticlePresets presets = Load();
        const ParticleEffect changed = MakeChangedEffect();
        ASSERT_NE(SaveEffect(changed), SaveEffect(ParticleEffect())) << "the round trip below would prove nothing";
        const uint64_t loaded = presets.GetVersion();

        EXPECT_FALSE(PathExists(GameFile()));
        ASSERT_TRUE(presets.SaveAs("Zeta", changed));
        ASSERT_TRUE(presets.SaveAs("Alpha", ParticleEffect()));
        EXPECT_GT(presets.GetVersion(), loaded);
        EXPECT_FALSE(PathExists(EngineFile())) << "only the game's file is written";

        const String saved = ReadFile(GameFile());
        EXPECT_LT(saved.find("Alpha"), saved.find("Zeta")) << saved.c_str();

        const ParticlePresets fresh = Load();
        ASSERT_EQ(fresh.List().size(), 2u);
        EXPECT_EQ(fresh.List()[0].name, "Alpha");
        EXPECT_EQ(fresh.List()[1].name, "Zeta");
        ASSERT_NE(fresh.Find("Zeta"), nullptr);
        EXPECT_EQ(SaveEffect(*fresh.Find("Zeta")), SaveEffect(changed));
        EXPECT_EQ(SaveEffect(*fresh.Find("Alpha")), SaveEffect(ParticleEffect()));
    }

    TEST_F(ParticlePresetsTest, ASavedPresetIsNotSanitized) {
        ParticlePresets presets = Load();
        ParticleEffect typo;
        typo.lifetimeMin = 5.0f;
        typo.lifetimeMax = 1.0f;
        typo.burstCount = -3;
        ASSERT_TRUE(presets.SaveAs("Typo", typo));

        const ParticlePresets fresh = Load();
        ASSERT_NE(fresh.Find("Typo"), nullptr);
        EXPECT_FLOAT_EQ(fresh.Find("Typo")->lifetimeMin, 5.0f);
        EXPECT_FLOAT_EQ(fresh.Find("Typo")->lifetimeMax, 1.0f);
        EXPECT_EQ(fresh.Find("Typo")->burstCount, -3);
    }

    TEST_F(ParticlePresetsTest, ASecondSaveOfANameReplacesAndAnEngineNameGetsAGameEntryThatWins) {
        WriteFile(EngineFile(), PresetFile(Preset("Alpha", 1)));
        ParticlePresets presets = Load();
        ASSERT_EQ(presets.OriginOf("Alpha"), ParticlePresetOrigin::Engine);

        ParticleEffect first;
        first.seed = 5;
        ASSERT_TRUE(presets.SaveAs("Alpha", first));
        EXPECT_EQ(presets.OriginOf("Alpha"), ParticlePresetOrigin::App);
        EXPECT_EQ(presets.Find("Alpha")->seed, 5u);
        ASSERT_EQ(presets.List().size(), 1u);

        ParticleEffect second;
        second.seed = 6;
        ASSERT_TRUE(presets.SaveAs("Alpha", second));
        EXPECT_EQ(presets.List().size(), 1u);
        EXPECT_EQ(presets.Find("Alpha")->seed, 6u);

        const ParticlePresets fresh = Load();
        EXPECT_EQ(fresh.Find("Alpha")->seed, 6u);
        EXPECT_EQ(fresh.List().size(), 1u);
        const String engine = ReadFile(EngineFile());
        EXPECT_EQ(engine, PresetFile(Preset("Alpha", 1))) << "the engine's file is never written";
    }

    TEST_F(ParticlePresetsTest, SaveAsKeepsAPresetAnotherWriterAddedSinceTheReload) {
        WriteFile(GameFile(), PresetFile(Preset("Alpha", 1)));
        ParticlePresets presets = Load();
        WriteFile(GameFile(), PresetFile(Preset("Alpha", 1) + Preset("Theirs", 2)));

        ASSERT_TRUE(presets.SaveAs("Mine", ParticleEffect()));

        EXPECT_NE(presets.Find("Theirs"), nullptr);
        const ParticlePresets reread = Load();
        EXPECT_NE(reread.Find("Theirs"), nullptr);
        EXPECT_NE(reread.Find("Mine"), nullptr);
        EXPECT_NE(reread.Find("Alpha"), nullptr);
    }

    TEST_F(ParticlePresetsTest, ASaveOverADeletedFileIsRefusedOnceAndThenWritesEveryPreset) {
        WriteFile(GameFile(), PresetFile(Preset("Alpha", 1) + Preset("Beta", 2)));
        ParticlePresets presets = Load();
        RemoveFileIfPresent(GameFile());

        const std::expected<void, String> refused = presets.SaveAs("Mine", ParticleEffect());
        ASSERT_FALSE(refused);
        EXPECT_NE(refused.error().find("was deleted: save again"), String::npos) << refused.error().c_str();
        EXPECT_FALSE(PathExists(GameFile()));
        EXPECT_EQ(presets.Find("Mine"), nullptr);

        ASSERT_TRUE(presets.SaveAs("Mine", ParticleEffect()));
        const ParticlePresets fresh = Load();
        EXPECT_EQ(fresh.List().size(), 3u);
        EXPECT_NE(fresh.Find("Alpha"), nullptr);
        EXPECT_NE(fresh.Find("Beta"), nullptr);
        EXPECT_NE(fresh.Find("Mine"), nullptr);

        // The next deletion is told again
        RemoveFileIfPresent(GameFile());
        EXPECT_FALSE(presets.SaveAs("Other", ParticleEffect()));
    }

    TEST_F(ParticlePresetsTest, ANameThatCannotBeSavedIsRefusedWithAReason) {
        ParticlePresets presets = Load();
        const uint64_t before = presets.GetVersion();
        const String tooLong(ParticlePresets::kMaxNameBytes + 1, 'a');
        for (const String& bad : {String(), String(" Lead"), String("Trail "), String("a/b"), String("a.b"), String("caf\xC3\xA9"), String("a<b"), tooLong}) {
            const std::expected<void, String> result = presets.SaveAs(bad, ParticleEffect());
            ASSERT_FALSE(result) << bad.c_str();
            EXPECT_FALSE(result.error().empty());
            EXPECT_FALSE(ParticlePresets::IsValidName(bad)) << bad.c_str();
        }
        EXPECT_FALSE(PathExists(GameFile()));
        EXPECT_EQ(presets.GetVersion(), before);

        const String longest(ParticlePresets::kMaxNameBytes, 'a');
        for (const String& good : {String("A"), String("Big fire_2-b"), longest}) {
            EXPECT_TRUE(ParticlePresets::IsValidName(good)) << good.c_str();
        }
    }

    TEST_F(ParticlePresetsTest, AFileThatCannotBeReadIsOneWarningAndIsNotSavedOver) {
        const String broken = "<root><presets><preset name=\"Alpha\"";
        WriteFile(EngineFile(), PresetFile(Preset("Beta", 2)));
        WriteFile(GameFile(), broken);
        const LogRecorder log;
        ParticlePresets presets = Load();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"ParticlePresets", "AppParticlePresets.xml"}), 1u);
        ASSERT_EQ(presets.List().size(), 1u) << "the engine's file still answers";
        EXPECT_FALSE(presets.SaveAs("New", ParticleEffect()));
        EXPECT_EQ(ReadFile(GameFile()), broken);

        // Mended on disk but not read again: what the library holds is still not the file's content
        const String mended = PresetFile(Preset("Alpha", 1));
        WriteFile(GameFile(), mended);
        EXPECT_FALSE(presets.SaveAs("New", ParticleEffect()));
        EXPECT_EQ(ReadFile(GameFile()), mended);

        // Broken after a good read: a save would drop what the person is writing
        presets.Reload();
        WriteFile(GameFile(), broken);
        EXPECT_FALSE(presets.SaveAs("New", ParticleEffect()));
        EXPECT_EQ(ReadFile(GameFile()), broken);
    }

    TEST_F(ParticlePresetsTest, AContentOverlayGetsTheWrite) {
        const Path overlay{_folder.PathOf("overlay")};
        ASSERT_TRUE(_files.SetContentOverlay(overlay));
        ParticlePresets presets = Load();

        ASSERT_TRUE(presets.SaveAs("Alpha", ParticleEffect()));
        EXPECT_FALSE(PathExists(GameFile()));
        EXPECT_TRUE(IsFile(overlay / "config" / kAppFile));
        presets.Reload();
        EXPECT_NE(presets.Find("Alpha"), nullptr);
    }

    TEST(ParticlePresetsShippedTest, TheEngineFileHoldsTheFourPresetsAndEachRuns) {
        EngineEnvironment::EnsureCoreServices();
        FileSystem files;
        files.AddContentRoot(Path(__FILE__).Parent().Parent().Parent());
        files.Initialize();
        ParticlePresets presets(files);
        const LogRecorder log;
        presets.Reload();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"ParticlePresets"}), 0u);
        ASSERT_EQ(presets.List().size(), 4u);
        for (const StringView name : {"Confetti", "Fire", "Smoke", "Sparks"}) {
            const ParticlePresetListing* const listing = FindListing(presets, name);
            ASSERT_NE(listing, nullptr) << name.data();
            EXPECT_EQ(listing->origin, ParticlePresetOrigin::Engine) << name.data();

            const ParticleEffect& effect = Require(presets.Find(name));
            EXPECT_EQ(SaveEffect(effect), SaveEffect(effect.Sanitized())) << name.data() << " holds a value outside its range";

            ParticleSimulation simulation;
            simulation.Reserve(effect.maxParticles);
            simulation.Play();
            for (int32_t step = 0; step < kStepsPerSecond; ++step) {
                simulation.Update(effect, Rect{0.0f, 0.0f, 0.0f, 0.0f}, kStep);
            }
            if (effect.looping) {
                EXPECT_GT(simulation.GetLiveCount(), 0u) << name.data();
            } else {
                // The count right after the burst: a second later part of it is dead
                ParticleSimulation burst;
                burst.Reserve(effect.maxParticles);
                burst.Play();
                burst.Update(effect, Rect{0.0f, 0.0f, 0.0f, 0.0f}, kStep);
                EXPECT_EQ(burst.GetLiveCount(), static_cast<size_t>(effect.burstCount)) << name.data();
                EXPECT_EQ(burst.GetDroppedCount(), 0u) << name.data();
            }
        }
    }

    TEST(ParticlePresetsShippedTest, TheShippedFlavoursAreTheOnesAsked) {
        EngineEnvironment::EnsureCoreServices();
        FileSystem files;
        files.AddContentRoot(Path(__FILE__).Parent().Parent().Parent());
        files.Initialize();
        ParticlePresets presets(files);
        presets.Reload();

        const ParticleEffect& fire = Require(presets.Find("Fire"));
        EXPECT_TRUE(fire.looping);
        EXPECT_EQ(fire.blend, BlendMode::Add);
        EXPECT_EQ(fire.frameClass, ParticleFrameClass::DecorativeLoop);
        const ParticleEffect& smoke = Require(presets.Find("Smoke"));
        EXPECT_TRUE(smoke.looping);
        EXPECT_EQ(smoke.blend, BlendMode::Alpha);
        EXPECT_EQ(smoke.frameClass, ParticleFrameClass::DecorativeLoop);
        EXPECT_GT(smoke.size.to, smoke.size.from) << "smoke grows";
        const ParticleEffect& sparks = Require(presets.Find("Sparks"));
        EXPECT_FALSE(sparks.looping);
        EXPECT_EQ(sparks.blend, BlendMode::Add);
        EXPECT_EQ(sparks.frameClass, ParticleFrameClass::FiniteEffect);
        const ParticleEffect& confetti = Require(presets.Find("Confetti"));
        EXPECT_FALSE(confetti.looping);
        EXPECT_EQ(confetti.blend, BlendMode::Alpha);
        EXPECT_EQ(confetti.frameClass, ParticleFrameClass::FiniteEffect);

        // Four different pictures, not one effect under four names
        EXPECT_NE(fire.seed, smoke.seed);
        EXPECT_NE(sparks.seed, confetti.seed);
        EXPECT_NE(fire.seed, sparks.seed);
    }

    TEST(ParticlePresetsFileTest, BothFilesAreEditableWithTheElementNameTheLibraryReads) {
        const EditableConfigRegistry& registry = EditableConfigRegistry::GetInstance();
        for (const StringView stem : {"ParticlePresets", "AppParticlePresets"}) {
            const EditableConfigEntry& entry = Require(registry.FindByStem(stem));
            EXPECT_EQ(entry.rootType, "ParticlePresetsFile") << stem.data();
            EXPECT_EQ(EditableConfigRegistry::ListElementName(entry, "presets"), "preset") << stem.data();
            EXPECT_TRUE(IsParticlePresetsConfig(PoolString::Intern(stem))) << stem.data();
        }
        EXPECT_FALSE(IsParticlePresetsConfig("AudioConfig"_intern));
        EXPECT_NE(registry.FindCheck("ParticlePresetsFile"), nullptr);
    }

    TEST(ParticlePresetsFileTest, TheMirrorOfTheShippedFileHoldsWhatTheLibraryReadsOfIt) {
        EngineEnvironment::EnsureCoreServices();
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(ReadShippedConfig("ParticlePresets.xml")));
        ParticlePresetsFile file;
        file.Deserialize(reader);
        ASSERT_FALSE(reader.HasErrors());

        FileSystem files;
        files.AddContentRoot(Path(__FILE__).Parent().Parent().Parent());
        files.Initialize();
        ParticlePresets presets(files);
        presets.Reload();
        ASSERT_EQ(file.presets.size(), presets.List().size());
        for (const ParticlePresetEntry& entry : file.presets) {
            EXPECT_EQ(SaveEffect(entry.effect), SaveEffect(Require(presets.Find(StringView(entry.name.data(), entry.name.size()))))) << entry.name.c_str();
        }
        EXPECT_TRUE(CheckParticlePresetsFile(file).empty());
    }

    TEST(ParticlePresetsFileTest, TheCheckNamesTheIndexOfAPresetTheLibraryCouldNotSaveOrKeep) {
        ParticlePresetsFile file;
        for (const char* name : {"Fire", "a/b", "", "Fire", " Smoke"}) {
            file.presets.push_back({});
            file.presets.back().name = name;
        }

        const Vector<String> reasons = CheckParticlePresetsFile(file);

        ASSERT_EQ(reasons.size(), 4u);
        EXPECT_NE(reasons[0].find("presets[1].name 'a/b'"), String::npos) << reasons[0].c_str();
        EXPECT_NE(reasons[1].find("presets[2].name ''"), String::npos) << reasons[1].c_str();
        EXPECT_NE(reasons[2].find("presets[3].name 'Fire' repeats presets[0]"), String::npos) << reasons[2].c_str();
        EXPECT_NE(reasons[3].find("presets[4]"), String::npos) << reasons[3].c_str();
    }

}  // namespace BECore::Tests
