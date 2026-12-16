#include <BECore/Assert/AssertEvent.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/ReflectedConfigDocumentTypes.h>
#include <Common/AssertBridge.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Vector<String> RefuseLimitAbove(const ProbeDocumentRoot& root, int32_t limit) {
            return root.limit > limit ? Vector<String>{Format("limit {} is above {}", root.limit, limit)} : Vector<String>{};
        }

        Vector<String> RefuseBigLimit(const ProbeDocumentRoot& root) {
            return RefuseLimitAbove(root, 10);
        }

    }  // namespace

    TEST(EditableConfigsTest, ADocumentIsFoundByItsStemAndByItsRootElement) {
        EditableConfigRegistry registry;
        const EditableConfig<ProbeDocumentRoot> byStem{{.stem = "ProbeByStem"}, registry};
        const EditableConfig<ProbeDocumentGuarded> byRoot{{.rootElement = "ProbeBindings"}, registry};

        const EditableConfigEntry& first = Require(registry.FindByStem("ProbeByStem"));
        EXPECT_EQ(first.rootType, "ProbeDocumentRoot");
        EXPECT_EQ(first.rootElement, "");
        EXPECT_NE(first.makeRoot, nullptr);
        EXPECT_EQ(registry.FindByRootElement("ProbeDocumentRoot"), nullptr);

        const EditableConfigEntry& second = Require(registry.FindByRootElement("ProbeBindings"));
        EXPECT_EQ(second.rootType, "ProbeDocumentGuarded");
        EXPECT_EQ(registry.FindByStem("ProbeBindings"), nullptr);
        EXPECT_EQ(registry.FindByStem("Other"), nullptr);
    }

    TEST(EditableConfigsTest, TheFileSpellsTheElementsOfTheListsItNames) {
        EditableConfigRegistry registry;
        const EditableConfig<ProbeDocumentGuarded> named{{.stem = "ProbeLists", .listElements = {{"sizes", "size"}, {"parts", "part"}}}, registry};

        const EditableConfigEntry& entry = Require(registry.FindByStem("ProbeLists"));
        EXPECT_EQ(EditableConfigRegistry::ListElementName(entry, "sizes"), "size");
        EXPECT_EQ(EditableConfigRegistry::ListElementName(entry, "parts"), "part");
        EXPECT_EQ(EditableConfigRegistry::ListElementName(entry, "marks"), "");
    }

    TEST(EditableConfigsTest, ASecondRegistrationOfAStemKeepsTheFirst) {
        EditableConfigRegistry registry;
        const EditableConfig<ProbeDocumentRoot> first{{.stem = "ProbeTaken"}, registry};
        EditableConfigEntry duplicate{"ProbeTaken", "", "ProbeDocumentGuarded", nullptr, {}};
        {
            // An engine assertion of the Debug presets, expected here
            const AssertBridge::Capture capture;
            registry.Register(duplicate);
        }

        EXPECT_EQ(Require(registry.FindByStem("ProbeTaken")).rootType, "ProbeDocumentRoot");
    }

    TEST(EditableConfigsTest, TheCheckIsFoundByTheRootTypeOfTheDocument) {
        EditableConfigRegistry registry;
        const EditableConfig<ProbeDocumentRoot> editable{{.stem = "ProbeChecked"}, registry};
        const ConfigCheck<ProbeDocumentRoot> check{&RefuseBigLimit, registry};

        EXPECT_EQ(registry.FindCheck("ProbeDocumentGuarded"), nullptr);
        const ConfigCheckFunction& run = Require(registry.FindCheck("ProbeDocumentRoot"));
        ProbeDocumentRoot root;
        EXPECT_TRUE(run(&root).empty());
        root.limit = 11;
        const Vector<String> reasons = run(&root);
        ASSERT_EQ(reasons.size(), 1U);
        EXPECT_EQ(reasons.front(), "limit 11 is above 10");
    }

    TEST(EditableConfigsTest, ACookableStemIsNoConflictInTheRegistryOfTheEditableOnes) {
        ContentCookRegistry cookers;
        const CookableConfig<ProbeDocumentRoot> cookable{"ProbeBoth", false, cookers};
        EditableConfigRegistry editable;
        const EditableConfig<ProbeDocumentGuarded> registered{{.stem = "ProbeBoth"}, editable};

        EXPECT_EQ(Require(cookers.Find("ProbeBoth")).rootType, "ProbeDocumentRoot");
        EXPECT_EQ(Require(editable.FindByStem("ProbeBoth")).rootType, "ProbeDocumentGuarded");
    }

}  // namespace BECore::Tests
