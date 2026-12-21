#include <BECore/Reflection/XmlDeserializer.h>
#include <Games/AppsConfig.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Reads @p xml (the text of a whole config file) into an AppsConfig and returns the errors in @p errors
        AppsConfig Load(StringView xml, Vector<DeserializeError>& errors) {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(xml));
            AppsConfig config;
            config.Deserialize(deserializer);
            errors = deserializer.GetErrors();
            return config;
        }

    }  // namespace

    TEST(AppsConfigTest, ReadsTheDefaultApp) {
        Vector<DeserializeError> errors;
        const auto config = Load(R"(<root><defaultApp name="Stress"/></root>)", errors);
        EXPECT_EQ(config._defaultApp._name.ToStringView(), "Stress");
        EXPECT_TRUE(errors.empty());
    }

    TEST(AppsConfigTest, NoDefaultAppLeavesTheNameEmpty) {
        Vector<DeserializeError> errors;
        const auto config = Load(R"(<root/>)", errors);
        EXPECT_TRUE(config._defaultApp._name.Empty());
        EXPECT_TRUE(errors.empty());
    }

    TEST(AppsConfigTest, ADefaultAppWithoutANameLeavesTheNameEmpty) {
        Vector<DeserializeError> errors;
        const auto config = Load(R"(<root><defaultApp/></root>)", errors);
        EXPECT_TRUE(config._defaultApp._name.Empty());
        EXPECT_TRUE(errors.empty());
    }

    TEST(AppsConfigTest, AnEmptyNameIsEmpty) {
        Vector<DeserializeError> errors;
        const auto config = Load(R"(<root><defaultApp name=""/></root>)", errors);
        EXPECT_TRUE(config._defaultApp._name.Empty());
    }

    TEST(AppsConfigTest, AnUnknownAttributeIsIgnored) {
        Vector<DeserializeError> errors;
        const auto config = Load(R"(<root level="3"><defaultApp name="Chess" colour="white"/><other/></root>)", errors);
        EXPECT_EQ(config._defaultApp._name.ToStringView(), "Chess");
        EXPECT_TRUE(errors.empty());
    }

}  // namespace BECore::Tests
