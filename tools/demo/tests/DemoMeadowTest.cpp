#include <BECore/Config/XmlDocument.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/WindComponent.h>
#include <BECore/UI/UIStrings.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Demo/DemoGame.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kPanelNode = "MeadowPanel";
        constexpr const char* kWindSlider = "MeadowWind";
        constexpr const char* kDensitySlider = "MeadowDensity";
        constexpr const char* kDistanceSlider = "MeadowDistance";
        constexpr const char* kGrass = "Grass";
        constexpr const char* kFlowers = "Flowers";
        constexpr const char* kTrees = "Trees";
        constexpr int kFramesToSettle = 6;

    }  // namespace

    /// The meadow of the shipped scene file: its three sliders against the wind and the plant fields, both ways
    class DemoMeadowTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            auto strings = XmlConfig::Create();
            const Path file = DemoRoot() / "config" / "UIStrings.xml";
            ASSERT_TRUE(strings.LoadFromFile(file)) << file.CStr();
            ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(strings.GetRoot()).empty());
            ASSERT_NO_FATAL_FAILURE(LoadScene());
        }

        void TearDown() override {
            DemoSceneFixture::TearDown();
            CoreManager::GetUIStrings().Clear();
        }

        void Show() {
            BECore::Tests::Require(AppManager::GetInstance().GetActive()->Cast<DemoGame>()).SwitchScene(DemoMeadowNames::scene);
            ASSERT_EQ(GetScene().GetName(), DemoMeadowNames::scene);
            Update();
        }

        void Slide(const char* slider, float at) {
            ClickOn(Component<UICanvasComponent>(kPanelNode), slider, at);
        }

        ModelScatterComponent& Field(const char* node) const {
            return Component<ModelScatterComponent>(node);
        }

        static String Shown(PoolString variable) {
            return String(CoreManager::GetUIVars().Get(variable));
        }
    };

    TEST_F(DemoMeadowTest, TheSlidersShowWhatTheSceneHolds) {
        ASSERT_NO_FATAL_FAILURE(Show());

        EXPECT_EQ(Shown(DemoMeadowNames::windVar), Format("{}", Component<WindComponent>("Wind")._strength));
        EXPECT_EQ(Shown(DemoMeadowNames::densityVar), Format("{}", Field(kGrass)._density));
        EXPECT_EQ(Shown(DemoMeadowNames::distanceVar), Format("{}", Field(kGrass)._drawDistance));
    }

    TEST_F(DemoMeadowTest, TheSlidersDriveTheWindAndThePlantsAndLeaveTheTrees) {
        ASSERT_NO_FATAL_FAILURE(Show());
        const float treeDensity = Field(kTrees)._density;
        const float treeDistance = Field(kTrees)._drawDistance;

        ASSERT_NO_FATAL_FAILURE(Slide(kWindSlider, 1.0f));
        ASSERT_NO_FATAL_FAILURE(Slide(kDensitySlider, 0.5f));
        ASSERT_NO_FATAL_FAILURE(Slide(kDistanceSlider, 1.0f));

        EXPECT_FLOAT_EQ(Component<WindComponent>("Wind")._strength, 3.0f);
        for (const char* const plants : {kGrass, kFlowers}) {
            SCOPED_TRACE(plants);
            EXPECT_FLOAT_EQ(Field(plants)._density, 0.5f);
            EXPECT_FLOAT_EQ(Field(plants)._drawDistance, 60.0f);
        }
        EXPECT_EQ(Field(kTrees)._density, treeDensity);
        EXPECT_EQ(Field(kTrees)._drawDistance, treeDistance);
        EXPECT_EQ(Shown(DemoMeadowNames::windVar), "3");
        EXPECT_EQ(Shown(DemoMeadowNames::densityVar), "0.5");
        EXPECT_EQ(Shown(DemoMeadowNames::distanceVar), "60");
    }

    TEST_F(DemoMeadowTest, AValueWrittenPastTheSlidersShowsOnThem) {
        ASSERT_NO_FATAL_FAILURE(Show());

        Component<WindComponent>("Wind")._strength = 2.0f;
        Field(kGrass)._density = 0.25f;
        Field(kGrass)._drawDistance = 12.0f;
        Update();

        EXPECT_EQ(Shown(DemoMeadowNames::windVar), "2");
        EXPECT_EQ(Shown(DemoMeadowNames::densityVar), "0.25");
        EXPECT_EQ(Shown(DemoMeadowNames::distanceVar), "12");
    }

    TEST_F(DemoMeadowTest, TheSceneDrawsItsPlantsWithNoErrorOrWarning) {
        GiveDevice();
        const BECore::Tests::LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(Show());
        for (int i = 0; i < kFramesToSettle; ++i) {
            Update();
            Draw();
        }

        LogEvent::Flush();
        EXPECT_EQ(log.Messages(LogLevel::Error, {}), Vector<String>{});
        EXPECT_EQ(log.Messages(LogLevel::Warning, {}), Vector<String>{});
        EXPECT_TRUE(_device->errors.empty());
        const auto isInstanced = [](const auto& draw) { return draw.instanceCount > 1; };
        EXPECT_TRUE(std::any_of(_device->draws.begin(), _device->draws.end(), isInstanced)) << "no plants were drawn";
    }

}  // namespace BECore::Demo::Tests
