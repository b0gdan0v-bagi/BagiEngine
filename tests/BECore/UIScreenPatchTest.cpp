// What a screen's save does to the text of its file when the forms differ by an added, a taken out or a replaced element or component:
// PatchScreenForms over a text of the test's own, no document and no file.

#include <BECore/Config/XmlDocument.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UIStack.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/Utils/FunctionRef.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Written by hand: comments, its own attribute order, an element that is switched off between two that load, a second component of a class
        constexpr const char* kScreen = R"(<?xml version="1.0" encoding="UTF-8"?>
<ui>
  <elements>
    <!-- the first -->
    <element type="UIElement" name="A" y="5" x="1"/>
    <element type="UIElement" name="Off" enabled="false" x="9"/>
    <!-- the second -->
    <element type="UIElement" name="B" x="2">
      <children>
        <element type="UIElement" name="B1" x="3"/>
      </children>
      <components>
        <component type="UITextComponent" text="B" wrap="false"/>
        <component type="UITextComponent" text="Ignored"/>
      </components>
    </element>
    <element type="UIElement" name="C" x="4">
      <components>
        <component type="UIInputClicker" action="Go"/>
      </components>
    </element>
  </elements>
  <variants>
    <variant when="orientation:portrait">
      <overrides>
        <set element="A" x="0"/>
      </overrides>
    </variant>
  </variants>
</ui>
)";

        String FormOf(const UIScreenContent& content) {
            XmlSerializer serializer;
            content.Serialize(serializer);
            return XmlFieldDiff::CompactText(serializer.GetRootNode());
        }

        /// What a load of the form gives, as the document keeps it
        String ReloadedForm(const UIScreenContent& content) {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(FormOf(content)));
            UIScreenContent reloaded;
            reloaded.Deserialize(deserializer);
            EXPECT_FALSE(deserializer.HasErrors());
            return FormOf(reloaded);
        }

        struct Outcome {
            String text;            // the patched file
            String wanted;          // the form the file is to load as
            String loaded;          // the form the patched file loads as
            Vector<String> errors;  // what did not load of the patched file
        };

        Outcome Patch(StringView file, FunctionRef<void(UIScreenContent&)> edit) {
            Outcome outcome;
            UIScreenContent content;
            EXPECT_TRUE(ReadScreenText(file, content).empty());
            const String was = FormOf(content);
            edit(content);
            outcome.wanted = ReloadedForm(content);

            XmlDocument document;
            EXPECT_TRUE(document.LoadFromString(file));
            PatchScreenForms(document.GetRoot().GetPugiNode(), outcome.wanted, was);
            outcome.text = document.ToText();

            UIScreenContent patched;
            outcome.errors = ReadScreenText(outcome.text, patched);
            outcome.loaded = FormOf(patched);
            return outcome;
        }

        bool Has(const Outcome& outcome, StringView part) {
            return outcome.text.find(part.data(), 0, part.size()) != String::npos;
        }

        /// The place of @p part in the patched file, to compare the order of two
        size_t At(const Outcome& outcome, StringView part) {
            return outcome.text.find(part.data(), 0, part.size());
        }

        IntrusivePtr<UIElement> NewElement(const char* name, float x) {
            auto element = New<UIElement>();
            element->name = PoolString::Intern(name);
            element->style.rect.x.value = x;
            return element;
        }

        /// The patched file loads as the form it was patched to, with no error
        void ExpectLoadsAsTheForm(const Outcome& outcome) {
            EXPECT_TRUE(outcome.errors.empty());
            EXPECT_EQ(outcome.loaded, outcome.wanted) << outcome.text.c_str();
        }

    }  // namespace

    TEST(UIScreenPatchTest, EqualFormsLeaveTheFileAlone) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent&) {});

        ExpectLoadsAsTheForm(outcome);
        EXPECT_TRUE(Has(outcome, "<!-- the first -->"));
        EXPECT_TRUE(Has(outcome, R"(<element type="UIElement" name="A" y="5" x="1")"));
    }

    TEST(UIScreenPatchTest, AnElementAddedAtTheEndIsWrittenAfterTheLastAndTheRestStays) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements.push_back(NewElement("Z", 7)); });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_GT(At(outcome, R"(name="Z")"), At(outcome, R"(name="C")"));
        EXPECT_TRUE(Has(outcome, "<!-- the second -->"));
        EXPECT_TRUE(Has(outcome, R"(name="Off" enabled="false")"));
    }

    TEST(UIScreenPatchTest, ANewElementIsWrittenWithoutDefaults) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements.push_back(NewElement("Z", 7)); });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_TRUE(Has(outcome, R"(<element type="UIElement" name="Z" x="7" />)")) << outcome.text.c_str();
    }

    TEST(UIScreenPatchTest, AnElementAddedBesideAnElementThatIsSwitchedOffKeepsIt) {
        const Outcome before = Patch(kScreen, [](UIScreenContent& content) { content.elements.insert(content.elements.begin(), NewElement("Z", 7)); });
        const Outcome middle = Patch(kScreen, [](UIScreenContent& content) { content.elements.insert(content.elements.begin() + 1, NewElement("Z", 7)); });
        const Outcome after = Patch(kScreen, [](UIScreenContent& content) { content.elements.insert(content.elements.begin() + 2, NewElement("Z", 7)); });

        for (const Outcome* outcome : {&before, &middle, &after}) {
            ExpectLoadsAsTheForm(*outcome);
            EXPECT_TRUE(Has(*outcome, R"(name="Off" enabled="false" x="9")"));
        }
        EXPECT_LT(At(before, R"(name="Z")"), At(before, R"(name="A")"));
        EXPECT_GT(At(after, R"(name="Z")"), At(after, R"(name="B")"));
        EXPECT_LT(At(after, R"(name="Z")"), At(after, R"(name="C")"));
    }

    TEST(UIScreenPatchTest, TheFirstChildOfAnElementWithNoneMakesTheWrapper) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements[2]->children.push_back(NewElement("C1", 1)); });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_TRUE(Has(outcome, "<children>"));
        EXPECT_GT(At(outcome, R"(name="C1")"), At(outcome, R"(name="C")"));
    }

    TEST(UIScreenPatchTest, AnElementTakenOutGoesAndTheCommentsAndWhatDoesNotLoadStay) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements.erase(content.elements.begin()); });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_FALSE(Has(outcome, R"(name="A")"));
        EXPECT_TRUE(Has(outcome, R"(name="Off" enabled="false")"));
        EXPECT_TRUE(Has(outcome, "<!-- the second -->"));
        EXPECT_TRUE(Has(outcome, "<variants>"));
    }

    TEST(UIScreenPatchTest, AChildTakenOutLeavesTheEmptyWrapperWhichLoadsAsAnEmptyList) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements[1]->children.clear(); });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_FALSE(Has(outcome, R"(name="B1")"));
    }

    TEST(UIScreenPatchTest, AComponentAddedGoesNextToTheOneOfTheFileAndTheSecondOfAClassStays) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements[1]->AddComponent<UIInputClicker>().action = "Open"_intern; });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_TRUE(Has(outcome, R"(action="Open")"));
        EXPECT_TRUE(Has(outcome, R"(text="Ignored")"));
    }

    TEST(UIScreenPatchTest, AComponentTakenOutGoesAndTheOthersStay) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements[2]->components.clear(); });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_FALSE(Has(outcome, R"(action="Go")"));
    }

    TEST(UIScreenPatchTest, ATwinOfARemovedComponentIsWhatTheFileLoadsAsThenSoTheSaveCheckRefusesIt) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements[1]->components.clear(); });

        // The file's second text component loads in the place of the first: the form differs, which the check of a save finds
        EXPECT_NE(outcome.loaded, outcome.wanted);
    }

    TEST(UIScreenPatchTest, AChangedClassMakesTheElementAnew) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) {
            auto stack = New<UIStack>();
            stack->name = "S"_intern;
            content.elements[1] = stack;
        });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_TRUE(Has(outcome, R"(type="UIStack")"));
        EXPECT_FALSE(Has(outcome, R"(name="B")"));
        EXPECT_TRUE(Has(outcome, R"(name="Off" enabled="false")"));
    }

    TEST(UIScreenPatchTest, AChangedFieldIsPatchedInPlaceAndTheAttributeOrderStays) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) { content.elements[0]->style.rect.x.value = 40; });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_TRUE(Has(outcome, R"(<element type="UIElement" name="A" y="5" x="40")"));
        EXPECT_TRUE(Has(outcome, "<!-- the first -->"));
    }

    TEST(UIScreenPatchTest, EditsToTwoListsAreOnePatch) {
        const Outcome outcome = Patch(kScreen, [](UIScreenContent& content) {
            content.elements.push_back(NewElement("Z", 7));
            content.elements[1]->children.push_back(NewElement("B2", 5));
        });

        ExpectLoadsAsTheForm(outcome);
        EXPECT_TRUE(Has(outcome, R"(name="B1")"));
        EXPECT_TRUE(Has(outcome, R"(name="B2")"));
        EXPECT_TRUE(Has(outcome, R"(name="Z")"));
        // B changed and C did not: B is patched where it stands, with what the file holds besides
        EXPECT_TRUE(Has(outcome, "<!-- the second -->"));
        EXPECT_TRUE(Has(outcome, R"(text="Ignored")"));
        EXPECT_TRUE(Has(outcome, R"(<element type="UIElement" name="C" x="4">)"));
    }

}  // namespace BECore::Tests
