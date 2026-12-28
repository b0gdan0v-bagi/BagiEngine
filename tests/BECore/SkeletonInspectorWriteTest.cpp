// The writes of the inspector's generic editor into a SkeletonComponent: the fields are set past Play() and the editor does not say which one it wrote.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/SkeletonComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "test_skeleton_inspector";
        constexpr float kStep = 0.25f;  // a power of two, so the times add up exactly

        String SkeletonPath(const char* file) {
            return Format("{}/{}.skeleton.xml", kMount, file);
        }

        /// As the inspector writes: a component that does not ask to be told hears nothing
        void InspectorWrite(IComponent& component, StringView field, const PropertyValue& value) {
            ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, value, {.allowInterning = true}).has_value()) << String(field).c_str();
            if (component.WantsInspectorWrites()) {
                component.OnPropertyWritten({});
            }
        }

    }  // namespace

    class SkeletonInspectorWriteTest : public MountedFolderTest {
    protected:
        SkeletonInspectorWriteTest() : MountedFolderTest(kMount) {}

        void SetUp() override {
            MountedFolderTest::SetUp();
            CoreManager::GetResourceManager().ClearCache();
            SkeletonData data = MakeArmSkeleton();
            WriteFile(_dir / "first.skeleton.xml", SaveSkeletonXml(data));
            data.name = "second"_intern;
            WriteFile(_dir / "second.skeleton.xml", SaveSkeletonXml(data));
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
            MountedFolderTest::TearDown();
        }

        /// A scene that was never updated, with one skeleton of @p file
        void Load(const char* file) {
            const String xml = Format(R"(<SceneManager><scenes><scene type="Scene" name="Stage"><nodes><node name="Hero"><components>
  <component type="TransformComponent"/><component type="SkeletonComponent" skeleton="{}" clip="idle"/></components></node></nodes></scene></scenes></SceneManager>)",
                                      SkeletonPath(file));
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        void Step() {
            CoreManager::GetTime().Advance(kStep);
            _manager->UpdateAll();
        }

        SkeletonComponent& Hero() const {
            SceneNode& node = Require(FindNodeBelow(Require(_manager->GetSceneByName("Stage"_intern)).GetRootNode(), "Hero"));
            return Require(node.GetComponent<SkeletonComponent>().Get());
        }

        /// The name in the data of the bound skeleton; empty with none
        PoolString BoundName() const {
            const IntrusivePtr<SkeletonResource>& resource = Hero().GetResource();
            return resource ? resource->GetData().name : PoolString{};
        }

        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SkeletonInspectorWriteTest, AnotherSkeletonReplacesTheBoundOne) {
        ASSERT_NO_FATAL_FAILURE(Load("first"));
        Step();
        ASSERT_EQ(BoundName(), "arm"_intern);

        ASSERT_NO_FATAL_FAILURE(InspectorWrite(Hero(), "skeleton", PropertyValue(SkeletonPath("second"))));

        EXPECT_EQ(BoundName(), "second"_intern);
    }

    TEST_F(SkeletonInspectorWriteTest, ACorrectPathAfterAFailedOneLoads) {
        ASSERT_NO_FATAL_FAILURE(Load("missing"));
        Step();
        ASSERT_TRUE(BoundName().Empty());

        ASSERT_NO_FATAL_FAILURE(InspectorWrite(Hero(), "skeleton", PropertyValue(SkeletonPath("first"))));

        EXPECT_EQ(BoundName(), "arm"_intern);
    }

    TEST_F(SkeletonInspectorWriteTest, APickInASceneThatWasNeverUpdatedBinds) {
        ASSERT_NO_FATAL_FAILURE(Load("first"));

        ASSERT_NO_FATAL_FAILURE(InspectorWrite(Hero(), "skeleton", PropertyValue(SkeletonPath("second"))));

        EXPECT_EQ(BoundName(), "second"_intern);
    }

    TEST_F(SkeletonInspectorWriteTest, AnEditOfAnotherFieldKeepsThePlayerAndItsTime) {
        ASSERT_NO_FATAL_FAILURE(Load("first"));
        Step();

        ASSERT_NO_FATAL_FAILURE(InspectorWrite(Hero(), "loop", PropertyValue(false)));
        Step();

        ASSERT_EQ(Hero()._state.size(), 1u);
        EXPECT_FLOAT_EQ(Hero()._state[0].time, 2 * kStep);
    }

}  // namespace BECore::Tests
