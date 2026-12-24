#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Stress/Components/StressVegetationComponent.h>
#include <Stress/VegetationField.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr StringView kPlants = "Plants";
        constexpr StringView kTrees = "Trees";

    }  // namespace

    class StressVegetationTest : public StressSceneFixture {
    protected:
        void TearDown() override {
            _field.Reset();
            StressSceneFixture::TearDown();
            CoreManager::GetResourceManager().ClearCache();
        }

        /// The component on a node of a scene the game starts with, the one whose own load the count does not change: its contract does not depend
        /// on a scene file
        void StartVegetation(uint32_t count) {
            CoreManager::GetResourceManager().ClearCache();
            StartGame({"--stress-scene=cube"});
            SetCount(count);
            _field = _manager->GetActiveScene()->GetRootNode().AddChild("Vegetation"_intern);
            _component = New<StressVegetationComponent>();
            // The app's own content is not mounted in the test environment: the plants are read from the sources
            _component->_grassModel = ShippedModel("vegetation_grass.glb");
            _component->_flowerModel = ShippedModel("vegetation_flower.glb");
            _component->_treeModel = ShippedModel("vegetation_tree.glb");
            _field->AddComponent(_component);
        }

        static PoolString ShippedModel(const char* name) {
            return PoolString::Intern((ShippedSceneConfig().Parent().Parent() / "assets" / "models" / name).View());
        }

        /// The scatter components of the child nodes named @p name, in the order of the nodes
        Vector<IntrusivePtr<ModelScatterComponent>> Fields(StringView name) const {
            Vector<IntrusivePtr<ModelScatterComponent>> fields;
            for (const auto& node : _field->GetChildren()) {
                if (node->GetName().ToStringView() == name) {
                    fields.push_back(node->GetComponent<ModelScatterComponent>());
                }
            }
            return fields;
        }

        size_t PlacesOf(StringView name) const {
            size_t places = 0;
            for (const auto& field : Fields(name)) {
                places += field->_places.size();
            }
            return places;
        }

        IntrusivePtr<SceneNode> _field;
        IntrusivePtr<StressVegetationComponent> _component;
    };

    TEST_F(StressVegetationTest, TheFieldsHoldTheCountOfPlantsAndFollowIt) {
        BECore::Tests::LogRecorder log;
        constexpr uint32_t kCount = 5000;
        StartVegetation(kCount);
        Update();

        for (const uint32_t count : {kCount, 2 * kCount, 300u}) {
            SetCount(count);
            Update();
            EXPECT_EQ(PlacesOf(kPlants) + PlacesOf(kTrees), count);
        }

        SetCount(kCount);
        Update();
        ASSERT_EQ(Fields(kPlants).size(), 1u);
        ASSERT_EQ(Fields(kTrees).size(), 1u);
        for (const auto& node : _field->GetChildren()) {
            EXPECT_TRUE(node->IsGenerated()) << node->GetName().CStr();
            const auto field = node->GetComponent<ModelScatterComponent>();
            for (const auto& resource : field->GetResources()) {
                EXPECT_TRUE(resource) << node->GetName().CStr();
            }
            for (const ScatterPlace& place : field->_places) {
                ASSERT_GE(place.model, 0);
                ASSERT_LT(static_cast<size_t>(place.model), field->_models.size());
            }
        }
        EXPECT_GT(Fields(kPlants)[0]->_drawDistance, 0.0f) << "grass and flowers fade out inside the field";
        EXPECT_EQ(Fields(kTrees)[0]->_drawDistance, 0.0f) << "trees have no limit";

        SetCount(0);
        Update();
        EXPECT_TRUE(_field->GetChildren().empty()) << "a field with no places would fill its area";
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

    TEST_F(StressVegetationTest, MorePlantsThanOneFieldTakesAreSplitOverSeveral) {
        constexpr uint32_t kCount = static_cast<uint32_t>(kMaxScatterInstances) + 5000;
        StartVegetation(kCount);
        Update();

        const auto plants = Fields(kPlants);
        ASSERT_EQ(plants.size(), 2u);
        EXPECT_EQ(plants[0]->_places.size(), kMaxScatterInstances);
        EXPECT_LE(plants[1]->_places.size(), kMaxScatterInstances);
        EXPECT_EQ(PlacesOf(kPlants) + PlacesOf(kTrees), kCount);

        SetCount(100);
        Update();
        EXPECT_EQ(Fields(kPlants).size(), 1u);
        EXPECT_EQ(PlacesOf(kPlants) + PlacesOf(kTrees), 100u);
    }

    TEST_F(StressVegetationTest, NothingIsRebuiltWhileTheStateStandsStill) {
        constexpr uint32_t kCount = 2000;
        StartVegetation(kCount);
        Update();
        const uint32_t revision = Fields(kPlants)[0]->GetRevision();
        SetCount(kCount);  // an equal count does not move the version
        Update();

        BECore::Tests::ExpectNoAllocations([&] {
            for (int frame = 0; frame < 16; ++frame) {
                Update();
            }
        });

        EXPECT_EQ(Fields(kPlants)[0]->GetRevision(), revision);
    }

    TEST_F(StressVegetationTest, AWrittenModelIsTakenAtTheNextUpdate) {
        StartVegetation(100);
        Update();

        _component->_grassModel = ShippedModel("vegetation_flower.glb");
        _component->OnPropertyWritten({});
        Update();

        EXPECT_EQ(Fields(kPlants)[0]->_models[0].model, ShippedModel("vegetation_flower.glb"));
    }

}  // namespace BECore::Stress::Tests
