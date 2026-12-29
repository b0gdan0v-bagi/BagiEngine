// A `<Bindings>` document read and linked (BECore/Bindings): what each form resolves to, and every refusal with the names its message says.

#include <BECore/Bindings/BindingData.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/BindingsTestTypes.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Values/ValueLinkScope.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Events/InputEvents.h>
#include <Generated/BindingsTestTypes.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace BindingsData;

    namespace {

        using Linked = std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>>;

        constexpr StringView kContext = R"(<context ui="BndUi" view="BndFacts"/>)";

        constexpr StringView kEveryForm = R"xml(<Bindings>
            <context ui="BndUi" view="BndFacts"/>
            <formulas><formula name="doubled" expr="view.count * 2"/></formulas>
            <bindings>
                <binding id="open" on="ActionEvent" when="event.action == 'Options'" call="ui.Open"/>
                <binding on="ActionEvent" call="ui.SetNumber" args="event.value, doubled"/>
                <binding id="flash" on="ui.panel.ok.pressed" when="event.times > doubled" call="ui.panel.ok.Flash" args="event.times + view.count"/>
                <binding on="BndScored" call="ui.SetNumber" args="event.who, max(event.points, 3)"/>
                <binding on="BndScored" call="ui.SetTitle" args=" event.note "/>
                <binding on="ui.panel.ok.released" call="ui.SetScreen" args="select(view.over, Over, Menu)"/>
                <binding on="BndScored" call="ui.SetScores" args="view.scores"/>
            </bindings>
        </Bindings>)xml";

        Linked Read(StringView xml) {
            XmlDeserializer reader;
            EXPECT_TRUE(reader.LoadFromString(xml)) << String(xml).c_str();
            return ReadBindings(reader, "test.xml");
        }

        /// A document of the rules @p bindings over @p context
        String Document(StringView bindings, StringView context = kContext) {
            return Format("<Bindings>{}<bindings>{}</bindings></Bindings>", context, bindings);
        }

        String Lines(const Vector<String>& problems) {
            String text;
            for (const String& problem : problems) {
                text += problem;
                text += '\n';
            }
            return text;
        }

        bool Says(const String& problem, StringView words) {
            return StringView(problem).find(words) != StringView::npos;
        }

        /// The rule @p binding is refused with one problem, which names the document and says every one of @p words
        void ExpectRefused(StringView binding, const Vector<StringView>& words) {
            const Linked linked = Read(Document(binding));
            ASSERT_FALSE(linked.has_value()) << String(binding).c_str();
            ASSERT_EQ(linked.error().size(), 1U) << Lines(linked.error()).c_str();
            const String& problem = linked.error().front();
            EXPECT_TRUE(Says(problem, "Bindings 'test.xml': ")) << problem.c_str();
            for (const StringView word : words) {
                EXPECT_TRUE(Says(problem, word)) << "no '" << String(word).c_str() << "' in: " << problem.c_str();
            }
        }

        /// What the linked form is for: the call made from nothing but it and the objects of the levels
        void Perform(const LinkedBinding& binding, const Context& context) {
            if (!binding.when.Evaluate(context)) {
                return;
            }
            Array<RegisterImage, kMaxBindingArguments> images;
            Array<const void*, kMaxBindingArguments> arguments{};
            for (size_t i = 0; i < binding.call.arguments.size(); ++i) {
                const BindingArgument& argument = binding.call.arguments[i];
                if (argument.field.has_value()) {
                    arguments[i] = static_cast<const char*>(context.Object(argument.field->level)) + argument.field->offset;
                } else {
                    argument.value.Evaluate(context, images[i]);
                    arguments[i] = images[i].bytes.data();
                }
            }
            // The objects of the test's levels are not const
            auto* level = const_cast<char*>(static_cast<const char*>(context.Object(binding.call.target.level)));
            binding.call.method->invokeValues(level + binding.call.target.offset, arguments.data());
        }

        /// Every binding of the source of @p payload, which is the delivered event
        template <typename T>
        void Deliver(const LinkedBindings& linked, size_t source, Context& context, const T& payload) {
            ASSERT_EQ(linked.sources[source].event->Hash(), T::GetStaticTypeMeta().typeHash);
            context.Set(linked.EventLevel(), payload);
            for (const LinkedBinding& binding : linked.bindings) {
                if (binding.source == source) {
                    Perform(binding, context);
                }
            }
        }

        TEST(BindingsLoadTest, EachSourceIsListedOnceAndEachRuleSaysWhatItReads) {
            const Linked read = Read(kEveryForm);
            ASSERT_TRUE(read.has_value()) << Lines(read.error()).c_str();
            const LinkedBindings& linked = **read;
            ASSERT_EQ(linked.bindings.size(), 7U);
            ASSERT_EQ(linked.sources.size(), 4U);
            EXPECT_EQ(linked.levels.Size(), 2U);
            EXPECT_EQ(linked.EventLevel(), 2U);
            EXPECT_EQ(linked.bindings[0].name, "binding 'open' (#1)");
            EXPECT_EQ(linked.bindings[1].name, "binding #2");
            EXPECT_EQ(linked.bindings[0].source, linked.bindings[1].source);
            EXPECT_EQ(linked.bindings[3].source, linked.bindings[6].source);

            const BindingSource& action = linked.sources[linked.bindings[0].source];
            EXPECT_EQ(action.event->Name(), "ActionEvent");
            EXPECT_EQ(action.member, nullptr);
            const BindingSource& pressed = linked.sources[linked.bindings[2].source];
            ASSERT_NE(pressed.member, nullptr);
            EXPECT_EQ(pressed.member->name, "pressed");
            EXPECT_EQ(pressed.event->Name(), "BndPress");
            EXPECT_EQ(pressed.object.type->Name(), "BndButton");
            const BndUi ui;
            EXPECT_EQ(reinterpret_cast<const char*>(&ui) + pressed.object.offset, reinterpret_cast<const char*>(&ui.panel.ok));

            const LevelMask uiLevel = LevelBit(0);
            const LevelMask viewLevel = LevelBit(1);
            const LevelMask eventLevel = LevelBit(2);
            EXPECT_EQ(linked.bindings[0].when.Reads(), eventLevel);
            EXPECT_EQ(linked.bindings[0].call.reads, uiLevel);
            EXPECT_EQ(linked.bindings[1].call.reads, uiLevel | viewLevel | eventLevel);
            EXPECT_EQ(linked.bindings[2].when.Reads(), viewLevel | eventLevel);
            ASSERT_EQ(linked.bindings[4].call.arguments.size(), 1U);
            EXPECT_TRUE(linked.bindings[4].call.arguments[0].field.has_value()) << "no program computes a String";
            EXPECT_EQ(linked.bindings[4].call.reads, uiLevel | eventLevel);
        }

        TEST(BindingsLoadTest, TheLinkedFormIsAllACallNeeds) {
            const Linked read = Read(kEveryForm);
            ASSERT_TRUE(read.has_value()) << Lines(read.error()).c_str();
            const LinkedBindings& linked = **read;
            BndUi ui;
            BndFacts view;
            view.count = 4;
            view.scores = {5, 6};
            Context context;
            context.Set(0, ui);
            context.Set(1, view);

            Deliver(linked, linked.bindings[0].source, context, InputEvents::ActionEvent("Other"_intern, "first"_intern));
            EXPECT_EQ(ui.opened, 0);
            EXPECT_EQ(ui.number, 8);
            Deliver(linked, linked.bindings[0].source, context, InputEvents::ActionEvent("Options"_intern, "second"_intern));
            EXPECT_EQ(ui.opened, 1);
            EXPECT_EQ(ui.name, "second"_intern);

            BndPress press;
            press.times = 8;
            Deliver(linked, linked.bindings[2].source, context, press);
            EXPECT_EQ(ui.panel.ok.flashed, 0);
            press.times = 10;
            Deliver(linked, linked.bindings[2].source, context, press);
            EXPECT_EQ(ui.panel.ok.flashed, 14);

            BndScored scored;
            scored.points = 1;
            scored.who = "ann"_intern;
            scored.note = "a note";
            Deliver(linked, linked.bindings[3].source, context, scored);
            EXPECT_EQ(ui.name, "ann"_intern);
            EXPECT_EQ(ui.number, 3);
            EXPECT_EQ(ui.title, "a note");
            EXPECT_EQ(ui.scores, view.scores);

            view.over = true;
            Deliver(linked, linked.bindings[5].source, context, press);
            EXPECT_EQ(ui.screen, BndScreen::Over);
        }

        TEST(BindingsLoadTest, AnEventThatCannotBeBoundIsRefused) {
            ExpectRefused(R"(<binding on="BndScord" call="ui.Open"/>)", {"binding #1: on: ", "'BndScord'", "BndScored"});
            ExpectRefused(R"(<binding on="BndPress" call="ui.Open"/>)", {"on: ", "'BndPress' is not an event that can be reached by name"});
            ExpectRefused(R"(<binding on="SceneUpdateEvent" call="ui.Open"/>)", {"'SceneUpdateEvent'", "transition without 'on'"});
            ExpectRefused(R"(<binding on="SceneFixedUpdateEvent" call="ui.Open"/>)", {"'SceneFixedUpdateEvent'", "transition without 'on'"});
            ExpectRefused(R"(<binding on="AssertEvent" call="ui.Open"/>)", {"'AssertEvent'", "threads share it"});
            ExpectRefused(R"(<binding on="vue.panel.ok.pressed" call="ui.Open"/>)", {"on: ", "unknown level 'vue'"});
            ExpectRefused(R"(<binding on="ui.panel.okk.pressed" call="ui.Open"/>)", {"on: ", "'okk'"});
            ExpectRefused(R"(<binding on="ui.panel.rows.pressed" call="ui.Open"/>)", {"on: ", "'ui.panel.rows'", "not an object held by value"});
            ExpectRefused(R"(<binding on="ui.panel.ok.presed" call="ui.Open"/>)", {"'BndButton' has no event 'presed'", "pressed, released"});
            ExpectRefused(R"(<binding on="ui.panel.lost.gone" call="ui.Open"/>)", {"the payload of the event 'gone' of 'BndLost' is not registered"});
            ExpectRefused(R"(<binding on="ui." call="ui.Open"/>)", {"on: ", "'ui.' is not level[.path].event"});
            ExpectRefused(R"(<binding call="ui.Open"/>)", {"has no 'on'"});
        }

        TEST(BindingsLoadTest, AMethodThatCannotBeCalledIsRefused) {
            ExpectRefused(R"(<binding on="BndScored"/>)", {"has no 'call'"});
            ExpectRefused(R"(<binding on="BndScored" call="Open"/>)", {"call: ", "'Open' is not level[.path].Method"});
            ExpectRefused(R"(<binding on="BndScored" call="uy.Open"/>)", {"call: ", "unknown level 'uy'"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.panel.no.Flash"/>)", {"call: ", "'no'"});
            ExpectRefused(R"(<binding on="BndScored" call="event.Open"/>)", {"call: ", "'event' is read by 'when' and 'args' only"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.Opn"/>)", {"'BndUi' has no method 'Opn'", "Open", "SetNumber"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.Watch" args="1"/>)", {"'Watch'", "cannot be called from data"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.Steal" args="event.note"/>)", {"'Steal'", "by move"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.Nine" args="1, 2, 3, 4, 5, 6, 7, 8, 9"/>)", {"'Nine'", "takes 9 parameters"});
        }

        TEST(BindingsLoadTest, AnArgumentOrAConditionThatDoesNotFitIsRefused) {
            ExpectRefused(R"(<binding on="BndScored" call="ui.SetNumber" args="1"/>)", {"args: ", "'SetNumber' takes 2 argument(s) (key, value)", "given: 1"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.Open" args="1"/>)", {"'Open' takes 0 argument(s)", "given: 1"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.SetNumber" args="'a',"/>)", {"args: ", "argument #2 is empty"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.SetNumber" args="'a, 1"/>)", {"args: ", "(column 1)"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.SetNumber" args="'a', view.title"/>)", {"args, parameter 'value': ", "title", "(column 6)"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.SetTitle" args="'text'"/>)", {"args, parameter 'text': ", "takes a whole field"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.SetTitle" args=" view.key"/>)", {"parameter 'text'", "'key'", "(column 2)"});
            ExpectRefused(R"(<binding on="BndScored" call="ui.SetScores" args="view.count"/>)", {"parameter 'values'", "'count'"});
            ExpectRefused(R"(<binding on="BndScored" when="view.count" call="ui.Open"/>)", {"when: "});
            ExpectRefused(R"(<binding on="BndScored" when="view.cnt > 0" call="ui.Open"/>)", {"when: ", "'cnt'", "(column 1)"});
            ExpectRefused(R"(<binding on="BndScored" cal="ui.Open" call="ui.Open"/>)", {"'cal'"});
        }

        TEST(BindingsLoadTest, EveryProblemOfADocumentIsReported) {
            const Linked linked = Read(Document(R"(<binding id="a" on="NoSuchEvent" call="ui.Opn"/><binding id="a" on="BndScored" call="ui.SetNumber" args="event.missing, event.points"/>)"));
            ASSERT_FALSE(linked.has_value());
            const Vector<String>& problems = linked.error();
            ASSERT_EQ(problems.size(), 4U) << Lines(problems).c_str();
            EXPECT_TRUE(Says(problems[0], "binding 'a' (#1): on: ")) << problems[0].c_str();
            EXPECT_TRUE(Says(problems[1], "binding 'a' (#1): call: ")) << problems[1].c_str();
            EXPECT_TRUE(Says(problems[2], "binding 'a' (#2): an earlier binding has this id")) << problems[2].c_str();
            EXPECT_TRUE(Says(problems[3], "binding 'a' (#2): args, parameter 'key': ")) << problems[3].c_str();
        }

        TEST(BindingsLoadTest, TheLevelOfTheEventIsTheLinkersAndNeedsRoom) {
            const Linked taken = Read(Document(R"(<binding on="BndScored" call="ui.Open"/>)", R"(<context ui="BndUi" event="BndFacts"/>)"));
            ASSERT_FALSE(taken.has_value());
            ASSERT_EQ(taken.error().size(), 1U) << Lines(taken.error()).c_str();
            EXPECT_TRUE(Says(taken.error()[0], "context: the level name 'event' is reserved")) << taken.error()[0].c_str();

            constexpr StringView kSeven = R"(<context ui="BndUi" a="BndFacts" b="BndFacts" c="BndFacts" d="BndFacts" e="BndFacts" f="BndFacts"/>)";
            constexpr StringView kEight = R"(<context ui="BndUi" a="BndFacts" b="BndFacts" c="BndFacts" d="BndFacts" e="BndFacts" f="BndFacts" g="BndFacts"/>)";
            constexpr StringView kRule = R"(<binding on="BndScored" when="event.points > f.count" call="ui.Open"/>)";
            const Linked fits = Read(Document(kRule, kSeven));
            ASSERT_TRUE(fits.has_value()) << Lines(fits.error()).c_str();
            const Linked full = Read(Document(kRule, kEight));
            ASSERT_FALSE(full.has_value());
            ASSERT_EQ(full.error().size(), 1U) << Lines(full.error()).c_str();
            EXPECT_TRUE(Says(full.error()[0], "at most 7")) << full.error()[0].c_str();
        }

        TEST(BindingsLoadTest, ACookedDocumentLinksAsItsSource) {
            BindingsDocument document;
            {
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromString(kEveryForm));
                const ValueLinkScope scope("test.xml");
                document.Deserialize(reader);
                ASSERT_FALSE(reader.HasErrors());
            }
            BinarySerializer writer;
            document.Serialize(writer);
            BinaryDeserializer cooked;
            ASSERT_TRUE(cooked.LoadFromBuffer(writer.GetData()));

            const Linked fromBinary = ReadBindings(cooked, "test.bin");
            ASSERT_TRUE(fromBinary.has_value()) << Lines(fromBinary.error()).c_str();
            const Linked fromXml = Read(kEveryForm);
            ASSERT_TRUE(fromXml.has_value()) << Lines(fromXml.error()).c_str();
            const LinkedBindings& left = **fromXml;
            const LinkedBindings& right = **fromBinary;
            ASSERT_EQ(right.sources.size(), left.sources.size());
            ASSERT_EQ(right.bindings.size(), left.bindings.size());
            for (size_t i = 0; i < left.bindings.size(); ++i) {
                SCOPED_TRACE(left.bindings[i].name.c_str());
                EXPECT_EQ(right.bindings[i].name, left.bindings[i].name);
                EXPECT_EQ(right.bindings[i].source, left.bindings[i].source);
                EXPECT_EQ(right.bindings[i].call.method, left.bindings[i].call.method);
                EXPECT_EQ(right.bindings[i].call.arguments.size(), left.bindings[i].call.arguments.size());
                EXPECT_EQ(right.bindings[i].call.reads, left.bindings[i].call.reads);
                EXPECT_EQ(right.bindings[i].when.Reads(), left.bindings[i].when.Reads());
            }
        }

        TEST(BindingsLoadTest, AConfigThatIsNotABindingsDocumentIsRefused) {
            EngineEnvironment::EnsureCoreServices();
            const Linked missing = LoadBindings("NoSuchBindings");
            ASSERT_FALSE(missing.has_value());
            EXPECT_TRUE(Says(missing.error().front(), "Bindings 'NoSuchBindings': there is no such config")) << missing.error().front().c_str();

            const Linked other = LoadBindings("AssertHandlersConfig");
            ASSERT_FALSE(other.has_value());
            EXPECT_TRUE(Says(other.error().front(), "the document element is 'root', not 'Bindings'")) << other.error().front().c_str();
        }

    }  // namespace

}  // namespace BECore::Tests
