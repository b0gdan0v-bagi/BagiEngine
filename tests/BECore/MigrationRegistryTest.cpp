#include <BECore/Config/ContentVersion.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/Steps/EngineSteps.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using Migrate::MigrationContext;
    using Migrate::MigrationRegistry;
    using Migrate::MigrationStep;
    using Migrate::MigrationStepRegistrar;
    using Migrate::MigrationTrack;
    using Migrate::XmlTextDocument;

    namespace {

        void DoNothing(XmlTextDocument&, MigrationContext&) {}

        MigrationStep Step(uint32_t fromVersion, StringView name, StringView track = Migrate::kEngineTrack, StringView origin = "steps/s.cpp") {
            return MigrationStep{fromVersion, name, &DoNothing, track, origin};
        }

        String Refusal(const Vector<MigrationStep>& engineSteps, const Vector<MigrationStep>& gameSteps = {}) {
            const auto registry = MigrationRegistry::Create(engineSteps, gameSteps);
            return registry ? String{} : registry.error();
        }

        const MigrationStepRegistrar kProbeRegistrar{Step(1, "registrar-probe", "registrar-probe")};

    }  // namespace

    TEST(MigrationRegistryTest, TracksStandInVersionOrderTheEngineFirstThenByName) {
        const Vector<MigrationStep> engine{Step(2, "b"), Step(1, "a")};
        const Vector<MigrationStep> game{Step(1, "z", "zed"), Step(1, "m", "mine")};
        const auto registry = MigrationRegistry::Create(engine, game);
        ASSERT_TRUE(registry.has_value()) << registry.error().c_str();

        const Span<const MigrationTrack> tracks = registry->Tracks();
        ASSERT_EQ(tracks.size(), 3u);
        EXPECT_EQ(tracks[0].name, "engine");
        EXPECT_EQ(tracks[1].name, "mine");
        EXPECT_EQ(tracks[2].name, "zed");
        EXPECT_EQ(tracks[0].VersionAttribute(), "contentVersion");
        EXPECT_EQ(tracks[2].VersionAttribute(), "contentVersion.zed");
        EXPECT_EQ(tracks[0].Latest(), 3u);
        ASSERT_EQ(tracks[0].StepsFrom(1).size(), 2u);
        EXPECT_EQ(tracks[0].StepsFrom(1)[0].name, "a");
        ASSERT_EQ(tracks[0].StepsFrom(2).size(), 1u);
        EXPECT_EQ(tracks[0].StepsFrom(2)[0].name, "b");
        EXPECT_TRUE(tracks[0].StepsFrom(3).empty());
    }

    TEST(MigrationRegistryTest, TheEngineTrackStandsWithoutAStep) {
        const auto registry = MigrationRegistry::Create({});
        ASSERT_TRUE(registry.has_value());
        ASSERT_EQ(registry->Tracks().size(), 1u);
        EXPECT_EQ(registry->EngineTrack().name, "engine");
        EXPECT_EQ(registry->EngineTrack().Latest(), 1u);
    }

    TEST(MigrationRegistryTest, TheEngineStepsEndAtTheContentVersionTheEngineReads) {
        const auto registry = MigrationRegistry::Create(Migrate::EngineMigrationSteps());
        ASSERT_TRUE(registry.has_value()) << registry.error().c_str();
        EXPECT_EQ(registry->EngineTrack().Latest(), kContentVersion) << "a change of the content format adds a step AND bumps kContentVersion";
    }

    TEST(MigrationRegistryTest, AGapADuplicateAndARepeatedNameAreRefusedByName) {
        EXPECT_EQ(Refusal({Step(1, "a"), Step(3, "c", "engine", "BECore\\Migrate\\s0003.cpp")}), "track engine: step c (s0003.cpp) starts at version 3, 2 expected (a gap)");
        EXPECT_EQ(Refusal({Step(2, "b", "engine", "s0002.cpp")}), "track engine: step b (s0002.cpp) starts at version 2, 1 expected (a gap)");
        EXPECT_EQ(Refusal({Step(1, "a", "engine", "a.cpp"), Step(1, "c", "engine", "/x/c.cpp")}), "track engine: two steps from version 1: a (a.cpp) and c (c.cpp)");
        EXPECT_EQ(Refusal({Step(1, "a", "engine", "a.cpp"), Step(2, "a", "engine", "b.cpp")}), "track engine: the step name a is used twice (a.cpp and b.cpp)");
        EXPECT_EQ(Refusal({}, {Step(2, "b", "mine", "g.cpp")}), "track mine: step b (g.cpp) starts at version 2, 1 expected (a gap)");
    }

    TEST(MigrationRegistryTest, AStepThatCannotBeAStepIsRefused) {
        EXPECT_EQ(Refusal({Step(0, "a")}), "s.cpp: the step 'a' has from_version 0: a number from 1 up is expected");
        EXPECT_EQ(Refusal({Step(1, "-a")}), "s.cpp: the step name '-a' is not a name");
        EXPECT_EQ(Refusal({Step(1, "a b")}), "s.cpp: the step name 'a b' is not a name");
        EXPECT_EQ(Refusal({}, {Step(1, "a", "1x")}), "s.cpp: the step 'a' has the track '1x': letters, digits, _ and - only");
        EXPECT_EQ(Refusal({}, {Step(1, "a", "a.b")}), "s.cpp: the step 'a' has the track 'a.b': letters, digits, _ and - only");
        EXPECT_EQ(Refusal({}, {Step(1, "a")}), "s.cpp: the track 'engine' is the engine's; an app's steps declare a track of their own");
        EXPECT_EQ(Refusal({MigrationStep{.fromVersion = 1, .name = "a", .origin = "s.cpp"}}), "s.cpp: the step 'a' has no function");
    }

    TEST(MigrationRegistryTest, ARegistrarHandsItsStepToTheProgram) {
        const auto registry = MigrationRegistry::Create(Migrate::EngineMigrationSteps(), Migrate::RegisteredMigrationSteps());
        ASSERT_TRUE(registry.has_value()) << registry.error().c_str();
        bool found = false;
        for (const MigrationTrack& track : registry->Tracks()) {
            found = found || (track.name == "registrar-probe" && track.Latest() == 2);
        }
        EXPECT_TRUE(found);
    }

}  // namespace BECore::Tests
