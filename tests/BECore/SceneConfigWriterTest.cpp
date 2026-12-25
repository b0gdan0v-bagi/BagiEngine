// What a save writes of the `<scene>` element itself (Scene/CLAUDE.md).

#include <BECore/Config/XmlDocument.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        /// A scene class with a default of its own. Registered by hand: a reflected subclass of Scene would take `Scene` out of the factory of the whole
        /// test program, which registers a base only while it has none
        class SwWeightedScene final : public Scene {
        public:
            const ClassMeta& GetTypeMeta() const override {
                static const ClassMeta meta{StringUtils::GetHash(kTypeName), kTypeName};
                return meta;
            }

            void Serialize(ISerializer& s) const override {
                Scene::Serialize(s);
                Ser::Save(s, weight, "weight");
            }

            float weight = 3.0f;

        private:
            static constexpr StringView kTypeName = "SwWeightedScene";
        };

    }  // namespace

    TEST(SceneConfigWriterTest, AnAttributeIsLeftOutAtTheDefaultOfTheSceneClass) {
        const IntrusivePtr<SwWeightedScene> scene = New<SwWeightedScene>();
        AbstractFactory<Scene>::GetInstance().Register(scene->GetTypeMeta(), [] { return IntrusivePtr<Scene>(New<SwWeightedScene>()); });
        scene->Initialize();
        const auto savedScene = [&scene](XmlDocument& config) {
            EXPECT_TRUE(config.LoadFromString("<config/>"));
            EXPECT_TRUE(WriteSceneToConfig(config.GetRoot().GetPugiNode(), *scene));
            return config.GetRoot().GetPugiNode().child("scenes").child("scene");
        };

        XmlDocument unedited;
        EXPECT_FALSE(savedScene(unedited).attribute("weight"));

        scene->weight = 0.0f;
        XmlDocument edited;
        EXPECT_STREQ(savedScene(edited).attribute("weight").value(), "0");
    }

}  // namespace BECore::Tests
