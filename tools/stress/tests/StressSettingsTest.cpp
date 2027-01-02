#include <Stress/StressSettings.h>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    namespace {

        using Args = Vector<String>;

        std::expected<StressSettings, String> Parse(const Args& args) {
            CommandLine line;
            line.Set(args);
            return ParseStressSettings(line);
        }

        /// The error of @p args, which has to name @p flag
        void ExpectErrorNaming(const Args& args, StringView flag) {
            const auto result = Parse(args);
            ASSERT_FALSE(result.has_value()) << args[0].c_str();
            EXPECT_TRUE(result.error().find(String(flag)) != String::npos) << result.error().c_str();
        }

    }  // namespace

    TEST(StressSettingsTest, NoArgumentsGiveTheDefaults) {
        const auto result = Parse({});
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->scene, StressScene::Sprites);
        EXPECT_EQ(result->count, 2000u);
        EXPECT_EQ(result->frames, 3000u);
        EXPECT_EQ(result->warmup, 120u);
        EXPECT_FALSE(result->framesGiven);
        EXPECT_FALSE(result->ramp);
        EXPECT_FALSE(result->IsMeasuring());
        EXPECT_EQ(result->measure, StressMeasure::Work);
        EXPECT_DOUBLE_EQ(result->budgetMs, 16.6);
        EXPECT_FALSE(result->interleave);
        EXPECT_FALSE(result->noBatching);
        EXPECT_FALSE(result->noShadow);
        EXPECT_FALSE(result->noCulling);
        EXPECT_FALSE(result->lod);
        EXPECT_EQ(result->post, StressPost{});
        EXPECT_FALSE(result->ambientOcclusion.has_value());
        EXPECT_EQ(result->atlases, 4u);
        EXPECT_EQ(result->language, StressLanguage::En);
        EXPECT_EQ(result->load.spriteSize, 0u);
        EXPECT_EQ(result->load.world, 1u);
        EXPECT_EQ(result->load.churn, 0u);
        EXPECT_FALSE(result->load.mix);
        EXPECT_EQ(result->load.physicsMode, StressPhysicsMode::Shaken);
        EXPECT_EQ(result->load.physicsThreads, 0u);
    }

    TEST(StressSettingsTest, OtherFlagsOfTheProgramAreIgnored) {
        const auto result = Parse({"--headless", "--control", "--control-port=0", "--manual-clock", "--profile=trace.json"});
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->count, kDefaultCount);
    }

    TEST(StressSettingsTest, EveryFlagIsRead) {
        const auto result =
            Parse({"--stress-scene=ui", "--stress-count=300", "--stress-frames=600", "--stress-warmup=0", "--stress-ramp", "--stress-measure=cpu", "--stress-budget-ms=8.5", "--stress-interleave",
                   "--stress-no-batching", "--stress-no-shadow", "--stress-no-culling", "--stress-lod", "--stress-ao=high", "--stress-atlases=8", "--stress-language=ru"});
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->scene, StressScene::Ui);
        EXPECT_EQ(result->count, 300u);
        EXPECT_EQ(result->frames, 600u);
        EXPECT_EQ(result->warmup, 0u);
        EXPECT_TRUE(result->ramp);
        EXPECT_EQ(result->measure, StressMeasure::Cpu);
        EXPECT_DOUBLE_EQ(result->budgetMs, 8.5);
        EXPECT_TRUE(result->interleave);
        EXPECT_TRUE(result->noBatching);
        EXPECT_TRUE(result->noShadow);
        EXPECT_TRUE(result->noCulling);
        EXPECT_TRUE(result->lod);
        EXPECT_EQ(result->ambientOcclusion, Optional(AmbientOcclusionQuality::High));
        EXPECT_EQ(result->atlases, 8u);
        EXPECT_EQ(result->language, StressLanguage::Ru);
    }

    TEST(StressSettingsTest, AMeasuringRunIsAskedForByFramesOrByTheRamp) {
        const auto fixed = Parse({"--stress-frames=600"});
        ASSERT_TRUE(fixed.has_value());
        EXPECT_TRUE(fixed->framesGiven);
        EXPECT_TRUE(fixed->IsMeasuring());
        const auto ramp = Parse({"--stress-ramp"});
        ASSERT_TRUE(ramp.has_value());
        EXPECT_FALSE(ramp->framesGiven);
        EXPECT_TRUE(ramp->IsMeasuring());
        // The default number of frames alone, or a warm-up alone, starts nothing
        EXPECT_FALSE(Parse({"--stress-warmup=10", "--stress-count=5"})->IsMeasuring());
    }

    TEST(StressSettingsTest, TheSceneIsReadInAnyCase) {
        EXPECT_EQ(Parse({"--stress-scene=Sprites"})->scene, StressScene::Sprites);
        EXPECT_EQ(Parse({"--stress-scene=ENTITIES"})->scene, StressScene::Entities);
        EXPECT_EQ(Parse({"--stress-scene=uI"})->scene, StressScene::Ui);
        EXPECT_EQ(Parse({"--stress-language=RU"})->language, StressLanguage::Ru);
        EXPECT_EQ(Parse({"--stress-measure=Cpu"})->measure, StressMeasure::Cpu);
    }

    TEST(StressSettingsTest, TheBoundsOfTheNumbersAreInclusive) {
        EXPECT_EQ(Parse({"--stress-count=1"})->count, 1u);
        EXPECT_EQ(Parse({"--stress-count=4000000"})->count, kMaxCount);
        EXPECT_EQ(Parse({"--stress-frames=1"})->frames, 1u);
        EXPECT_EQ(Parse({"--stress-frames=1000000"})->frames, kMaxFrames);
        EXPECT_EQ(Parse({"--stress-warmup=1000000"})->warmup, kMaxFrames);
        EXPECT_EQ(Parse({"--stress-atlases=1"})->atlases, 1u);
        EXPECT_EQ(Parse({"--stress-atlases=8"})->atlases, 8u);
    }

    TEST(StressSettingsTest, ANumberOutOfItsBoundsNamesItsFlag) {
        ExpectErrorNaming({"--stress-count=0"}, "--stress-count");
        ExpectErrorNaming({"--stress-count=4000001"}, "--stress-count");
        ExpectErrorNaming({"--stress-frames=0"}, "--stress-frames");
        ExpectErrorNaming({"--stress-frames=1000001"}, "--stress-frames");
        ExpectErrorNaming({"--stress-warmup=1000001"}, "--stress-warmup");
        ExpectErrorNaming({"--stress-atlases=0"}, "--stress-atlases");
        ExpectErrorNaming({"--stress-atlases=9"}, "--stress-atlases");
    }

    TEST(StressSettingsTest, ANumberThatIsNotAWholeNumberNamesItsFlag) {
        ExpectErrorNaming({"--stress-count=abc"}, "--stress-count");
        ExpectErrorNaming({"--stress-count=12x"}, "--stress-count");
        ExpectErrorNaming({"--stress-count=1.5"}, "--stress-count");
        ExpectErrorNaming({"--stress-count=-5"}, "--stress-count");
        ExpectErrorNaming({"--stress-count=+5"}, "--stress-count");
        ExpectErrorNaming({"--stress-count=99999999999999"}, "--stress-count");
        ExpectErrorNaming({"--stress-frames= 5"}, "--stress-frames");
        ExpectErrorNaming({"--stress-warmup=x"}, "--stress-warmup");
    }

    TEST(StressSettingsTest, TheFrameMeasureHasADefaultBudgetOfItsOwn) {
        const auto result = Parse({"--stress-measure=frame"});
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->measure, StressMeasure::Frame);
        EXPECT_DOUBLE_EQ(result->budgetMs, kDefaultFrameBudgetMs);
        EXPECT_DOUBLE_EQ(Parse({"--stress-budget-ms=8", "--stress-measure=frame"})->budgetMs, 8.0);
    }

    TEST(StressSettingsTest, TheBudgetIsADecimalWithinItsBounds) {
        EXPECT_FLOAT_EQ(static_cast<float>(Parse({"--stress-budget-ms=8.3"})->budgetMs), 8.3f);
        EXPECT_DOUBLE_EQ(Parse({"--stress-budget-ms=1"})->budgetMs, kMinRampBudgetMs);
        EXPECT_DOUBLE_EQ(Parse({"--stress-budget-ms=1000"})->budgetMs, kMaxRampBudgetMs);
        for (const char* wrong : {"--stress-budget-ms=0.5", "--stress-budget-ms=1000.5", "--stress-budget-ms=-8", "--stress-budget-ms=", "--stress-budget-ms", "--stress-budget-ms=fast",
                                  "--stress-budget-ms=8ms", "--stress-budget-ms=nan", "--stress-budget-ms=inf"}) {
            ExpectErrorNaming({wrong}, "--stress-budget-ms");
        }
    }

    TEST(StressSettingsTest, TheSpriteSizeIsAWholeNumberUpToTheViewHeight) {
        EXPECT_EQ(Parse({"--stress-sprite-size=1"})->load.spriteSize, 1u);
        EXPECT_EQ(Parse({"--stress-sprite-size=1080"})->load.spriteSize, kMaxSpriteSize);
        for (const char* wrong : {"--stress-sprite-size=0", "--stress-sprite-size=1081", "--stress-sprite-size=12.5", "--stress-sprite-size=", "--stress-sprite-size"}) {
            ExpectErrorNaming({wrong}, "--stress-sprite-size");
        }
    }

    TEST(StressSettingsTest, TheWorldIsAWholeNumberOfViews) {
        EXPECT_EQ(Parse({"--stress-world=1"})->load.world, 1u);
        EXPECT_EQ(Parse({"--stress-world=8"})->load.world, kMaxWorld);
        for (const char* wrong : {"--stress-world=0", "--stress-world=9", "--stress-world=1.5", "--stress-world=", "--stress-world"}) {
            ExpectErrorNaming({wrong}, "--stress-world");
        }
    }

    TEST(StressSettingsTest, TheDecalsAreAWholeNumberUpToTheirBound) {
        EXPECT_EQ(Parse({})->load.decals, 0u);
        EXPECT_EQ(Parse({"--stress-decals=1024"})->load.decals, 1024u);
        for (const char* wrong : {"--stress-decals=0", "--stress-decals=65537", "--stress-decals=1.5", "--stress-decals=", "--stress-decals"}) {
            ExpectErrorNaming({wrong}, "--stress-decals");
        }
    }

    TEST(StressSettingsTest, TheTerrainLayersAreReadAndAnUnknownValueIsRefused) {
        EXPECT_EQ(Parse({})->load.terrainLayers, StressTerrainLayers::Off);
        EXPECT_EQ(Parse({"--stress-terrain-layers=Detiled"})->load.terrainLayers, StressTerrainLayers::Detiled);
        for (const char* wrong : {"--stress-terrain-layers=cheap", "--stress-terrain-layers=", "--stress-terrain-layers"}) {
            ExpectErrorNaming({wrong}, "--stress-terrain-layers");
        }
    }

    TEST(StressSettingsTest, TheChurnIsAWholeNumberOfSprites) {
        EXPECT_EQ(Parse({"--stress-churn=1"})->load.churn, 1u);
        EXPECT_EQ(Parse({"--stress-churn=4000000"})->load.churn, kMaxCount);
        for (const char* wrong : {"--stress-churn=0", "--stress-churn=4000001", "--stress-churn=-1", "--stress-churn=", "--stress-churn"}) {
            ExpectErrorNaming({wrong}, "--stress-churn");
        }
    }

    TEST(StressSettingsTest, TheMixIsABareFlag) {
        EXPECT_TRUE(Parse({"--stress-mix"})->load.mix);
        ExpectErrorNaming({"--stress-mix=1"}, "--stress-mix");
    }

    TEST(StressSettingsTest, ThePhysicsFlagsAreRead) {
        EXPECT_EQ(Parse({"--stress-scene=physics"})->scene, StressScene::Physics);
        EXPECT_EQ(Parse({"--stress-physics-mode=settled"})->load.physicsMode, StressPhysicsMode::Settled);
        EXPECT_EQ(Parse({"--stress-physics-mode=Shaken"})->load.physicsMode, StressPhysicsMode::Shaken);
        EXPECT_EQ(Parse({"--stress-physics-threads=1"})->load.physicsThreads, 1u);
        EXPECT_EQ(Parse({"--stress-physics-threads=32"})->load.physicsThreads, kMaxPhysicsThreads);
        for (const char* wrong : {"--stress-physics-threads=0", "--stress-physics-threads=33", "--stress-physics-threads="}) {
            ExpectErrorNaming({wrong}, "--stress-physics-threads");
        }
        for (const char* wrong : {"--stress-physics-mode=still", "--stress-physics-mode"}) {
            ExpectErrorNaming({wrong}, "--stress-physics-mode");
        }
    }

    TEST(StressSettingsTest, TheThreeDPhysicsFlagsAreRead) {
        EXPECT_EQ(Parse({"--stress-scene=Physics3D"})->scene, StressScene::Physics3D);
        const auto defaults = Parse({});
        EXPECT_EQ(defaults->load.physicsShape, StressPhysicsShape::Sphere);
        EXPECT_EQ(defaults->load.physicsFloor, StressPhysicsFloor::Box);
        EXPECT_EQ(Parse({"--stress-physics-shape=sphere"})->load.physicsShape, StressPhysicsShape::Sphere);
        EXPECT_EQ(Parse({"--stress-physics-shape=box"})->load.physicsShape, StressPhysicsShape::Box);
        EXPECT_EQ(Parse({"--stress-physics-shape=Capsule"})->load.physicsShape, StressPhysicsShape::Capsule);
        EXPECT_EQ(Parse({"--stress-physics-shape=hull"})->load.physicsShape, StressPhysicsShape::Hull);
        EXPECT_EQ(Parse({"--stress-physics-shape=MIXED"})->load.physicsShape, StressPhysicsShape::Mixed);
        EXPECT_EQ(Parse({"--stress-physics-floor=mesh"})->load.physicsFloor, StressPhysicsFloor::Mesh);
        EXPECT_EQ(Parse({"--stress-physics-floor=box"})->load.physicsFloor, StressPhysicsFloor::Box);
        for (const char* wrong : {"--stress-physics-shape=cone", "--stress-physics-shape=", "--stress-physics-shape"}) {
            ExpectErrorNaming({wrong}, "--stress-physics-shape");
        }
        for (const char* wrong : {"--stress-physics-floor=ice", "--stress-physics-floor=", "--stress-physics-floor"}) {
            ExpectErrorNaming({wrong}, "--stress-physics-floor");
        }
    }

    TEST(StressSettingsTest, AnUnknownChoiceNamesItsFlagAndTheChoices) {
        ExpectErrorNaming({"--stress-scene=3d"}, "--stress-scene");
        ExpectErrorNaming({"--stress-measure=wall"}, "--stress-measure");
        ExpectErrorNaming({"--stress-language=de"}, "--stress-language");
        const auto result = Parse({"--stress-scene=3d"});
        EXPECT_TRUE(result.error().find("sprites, entities, ui, cube, physics, cubes, crowd, physics3d, vegetation, terrain, ride") != String::npos) << result.error().c_str();
    }

    TEST(StressSettingsTest, AnEmptyValueIsAnError) {
        ExpectErrorNaming({"--stress-count="}, "--stress-count");
        ExpectErrorNaming({"--stress-scene="}, "--stress-scene");
        ExpectErrorNaming({"--stress-language="}, "--stress-language");
    }

    TEST(StressSettingsTest, AValuedFlagWithoutAValueIsAnError) {
        ExpectErrorNaming({"--stress-count"}, "--stress-count");
        ExpectErrorNaming({"--stress-scene"}, "--stress-scene");
        ExpectErrorNaming({"--stress-measure"}, "--stress-measure");
    }

    TEST(StressSettingsTest, ABareFlagWithAValueIsAnError) {
        ExpectErrorNaming({"--stress-ramp=1"}, "--stress-ramp");
        ExpectErrorNaming({"--stress-interleave=yes"}, "--stress-interleave");
        ExpectErrorNaming({"--stress-no-batching=1"}, "--stress-no-batching");
        ExpectErrorNaming({"--stress-no-culling=1"}, "--stress-no-culling");
        ExpectErrorNaming({"--stress-lod=1"}, "--stress-lod");
    }

    TEST(StressSettingsTest, EveryPostStepIsReadAndImpliesTheTonemap) {
        const StressPost tonemap{.tonemap = true};
        EXPECT_EQ(Parse({"--stress-post=tonemap"})->post, tonemap);
        EXPECT_EQ(Parse({"--stress-post=bloom"})->post, (StressPost{.tonemap = true, .bloom = true}));
        EXPECT_EQ(Parse({"--stress-post=fxaa"})->post, (StressPost{.tonemap = true, .fxaa = true}));
        EXPECT_EQ(Parse({"--stress-post=lut"})->post, (StressPost{.tonemap = true, .lut = true}));
        EXPECT_EQ(Parse({"--stress-post=vignette"})->post, (StressPost{.tonemap = true, .vignette = true}));
        EXPECT_EQ(Parse({"--stress-post=dof"})->post, (StressPost{.tonemap = true, .dof = true}));
        EXPECT_EQ(Parse({"--stress-post=taa"})->post, (StressPost{.tonemap = true, .taa = true}));
        EXPECT_EQ(Parse({"--stress-post=motionblur"})->post, (StressPost{.tonemap = true, .motionBlur = true}));
        EXPECT_EQ(Parse({"--stress-post=ssr"})->post, (StressPost{.tonemap = true, .screenReflections = true}));
        EXPECT_EQ(Parse({"--stress-post=all"})->post, (StressPost{true, true, true, true, true, true, true, true, true}));
        EXPECT_EQ(ToFlagValue(Parse({"--stress-post=motionblur,taa,dof"})->post), "tonemap,dof,taa,motionblur");
    }

    TEST(StressSettingsTest, AViewIsReadBesideTheStepsAndImpliesTheTonemap) {
        EXPECT_EQ(Parse({"--stress-post=depth"})->post, (StressPost{.tonemap = true, .view = PostView::Depth}));
        EXPECT_EQ(Parse({"--stress-post=Normals,normals"})->post, (StressPost{.tonemap = true, .view = PostView::Normals}));
        EXPECT_EQ(ToFlagValue(Parse({"--stress-post=motion"})->post), "tonemap,motion");
        EXPECT_EQ(Parse({"--stress-post=all"})->post.view, PostView::Picture) << "a view replaces the picture, so `all` asks for none";
        EXPECT_EQ(ToFlagValue(Parse({"--stress-post=normals,fxaa"})->post), "tonemap,fxaa,normals");
        EXPECT_EQ(ToFlagValue(Parse({"--stress-post=depth"})->post), "tonemap,depth");
    }

    TEST(StressSettingsTest, TwoViewsAtOnceAreAnError) {
        ExpectErrorNaming({"--stress-post=depth,normals"}, "--stress-post");
        ExpectErrorNaming({"--stress-post=normals,tonemap,depth"}, "--stress-post");
    }

    TEST(StressSettingsTest, ThePostListTakesAnyOrderAnyCaseAndDuplicates) {
        const StressPost expected{.tonemap = true, .bloom = true, .lut = true};
        EXPECT_EQ(Parse({"--stress-post=lut,bloom"})->post, expected);
        EXPECT_EQ(Parse({"--stress-post=BLOOM,Tonemap,lut,bloom"})->post, expected);
        EXPECT_EQ(Parse({"--stress-post=vignette,all"})->post, (StressPost{true, true, true, true, true, true, true, true, true}));
    }

    TEST(StressSettingsTest, ThePostListComesBackInTheCanonicalOrder) {
        EXPECT_EQ(ToFlagValue(StressPost{}), "none");
        EXPECT_EQ(ToFlagValue(Parse({"--stress-post=vignette,bloom"})->post), "tonemap,bloom,vignette");
        EXPECT_EQ(ToFlagValue(Parse({"--stress-post=all"})->post), "tonemap,bloom,fxaa,lut,vignette,dof,taa,motionblur,ssr");
        EXPECT_EQ(Parse({"--stress-post=tonemap,bloom,fxaa,lut,vignette,dof,taa,motionblur,ssr"})->post, Parse({"--stress-post=all"})->post);
    }

    TEST(StressSettingsTest, ABadPostListNamesItsFlag) {
        ExpectErrorNaming({"--stress-post"}, "--stress-post");
        ExpectErrorNaming({"--stress-post="}, "--stress-post");
        ExpectErrorNaming({"--stress-post=blom"}, "--stress-post");
        ExpectErrorNaming({"--stress-post=bloom,"}, "--stress-post");
        ExpectErrorNaming({"--stress-post=,bloom"}, "--stress-post");
        ExpectErrorNaming({"--stress-post=bloom,,fxaa"}, "--stress-post");
        const auto result = Parse({"--stress-post=bloom,glow"});
        ASSERT_FALSE(result.has_value());
        EXPECT_NE(result.error().find("glow"), String::npos) << "the name that is wrong";
        EXPECT_NE(result.error().find("vignette"), String::npos) << "and the names that are right";
    }

    TEST(StressSettingsTest, EveryOcclusionQualityIsReadInAnyCaseAndComesBack) {
        for (const AmbientOcclusionQuality quality : EnumUtils<AmbientOcclusionQuality>::Values()) {
            const String flag = Format("--stress-ao={}", ToFlagValue(Optional(quality)));
            EXPECT_EQ(Parse({flag})->ambientOcclusion, Optional(quality)) << flag.c_str();
        }
        EXPECT_EQ(Parse({"--stress-ao=Medium"})->ambientOcclusion, Optional(AmbientOcclusionQuality::Medium));
        EXPECT_EQ(ToFlagValue(Optional<AmbientOcclusionQuality>()), "none");
    }

    TEST(StressSettingsTest, ABadOcclusionQualityNamesItsFlag) {
        ExpectErrorNaming({"--stress-ao"}, "--stress-ao");
        ExpectErrorNaming({"--stress-ao="}, "--stress-ao");
        ExpectErrorNaming({"--stress-ao=none"}, "--stress-ao");
        ExpectErrorNaming({"--stress-ao=ultra"}, "--stress-ao");
    }

    TEST(StressSettingsTest, TheFirstOfARepeatedFlagWins) {
        EXPECT_EQ(Parse({"--stress-count=5", "--stress-count=6"})->count, 5u);
    }

    TEST(StressSettingsTest, TheFlagValuesRoundTrip) {
        for (const StressScene scene : EnumUtils<StressScene>::Values()) {
            EXPECT_EQ(ParseScene(ToFlagValue(scene)), scene);
        }
        for (const StressLanguage language : EnumUtils<StressLanguage>::Values()) {
            EXPECT_EQ(ParseLanguage(ToFlagValue(language)), language);
        }
        EXPECT_EQ(ToFlagValue(StressScene::Entities), "entities");
        EXPECT_EQ(ToFlagValue(StressLanguage::Ru), "ru");
        EXPECT_EQ(ToFlagValue(StressMeasure::Cpu), "cpu");
        EXPECT_EQ(ToFlagValue(StressPhysicsMode::Settled), "settled");
        EXPECT_EQ(ToFlagValue(StressPhysicsShape::Capsule), "capsule");
        EXPECT_EQ(ToFlagValue(StressPhysicsFloor::Mesh), "mesh");
        EXPECT_EQ(ToFlagValue(StressScene::Physics3D), "physics3d");
        EXPECT_EQ(ToFlagValue(StressMeasure::Frame), "frame");
        EXPECT_FALSE(ParseScene("").has_value());
        EXPECT_FALSE(ParseScene("sprite").has_value());
        EXPECT_FALSE(ParseLanguage("english").has_value());
    }

}  // namespace BECore::Stress::Tests
