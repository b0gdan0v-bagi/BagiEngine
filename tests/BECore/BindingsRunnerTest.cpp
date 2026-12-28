// Linked bindings run (BECore/Bindings): events call methods in document order, objects are asked for at each use, and a call may take anything away.

#include <BECore/Bindings/BindingSources.h>
#include <BECore/BindingsRunTestSupport.h>
#include <BECore/Logger/LogEvent.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Events/EventsByName.h>
#include <Events/InputEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace BindingsData;

    namespace {

        void Press(ObjectEvent<BndPress>& event, int32_t times, StringView label = {}) {
            BndPress press;
            press.times = times;
            press.label = String(label);
            event.Emit(press);
        }

        size_t Warnings(LogRecorder& log, StringView words) {
            LogEvent::Flush();
            return log.Count(LogLevel::Warning, {"Bindings 'run.xml'", words});
        }

        TEST(BindingsRunnerTest, EventsCallMethodsWithWhatTheLevelsAndTheEventHold) {
            RunRig rig(R"xml(<bindings>
                <binding on="ActionEvent" when="event.action == 'Options'" call="ui.Open"/>
                <binding on="BndScored" when="event.points > view.count" call="ui.SetNumber" args="event.who, event.points + view.count"/>
                <binding on="BndScored" call="ui.SetTitle" args="event.note"/>
                <binding on="ui.panel.ok.pressed" call="ui.panel.ok.Flash" args="event.times * 2"/>
                <binding on="ui.panel.ok.released" call="ui.SetScreen" args="select(view.over, Over, Menu)"/>
                <binding on="ui.panel.ok.released" call="ui.SetScores" args="view.scores"/>
                <binding on="ui.panel.ok.released" call="probe.Note" args="'released'"/>
            </bindings>)xml");
            rig.view.count = 3;
            rig.view.over = true;
            rig.view.scores = {4, 5};

            InputEvents::ActionEvent::Emit("Other"_intern);
            InputEvents::ActionEvent::Emit("Options"_intern);
            EXPECT_EQ(rig.ui.opened, 1);

            BndScored::Emit(2, "low"_intern, "kept");
            EXPECT_EQ(rig.ui.number, 0);
            EXPECT_EQ(rig.ui.title, "kept");
            BndScored::Emit(9, "high"_intern, "a note longer than a short string holds");
            EXPECT_EQ(rig.ui.name.ToStringView(), "high");
            EXPECT_EQ(rig.ui.number, 12);
            EXPECT_EQ(rig.ui.title, "a note longer than a short string holds");

            Press(rig.ui.panel.ok._pressed, 21);
            EXPECT_EQ(rig.ui.panel.ok.flashed, 42);
            Press(rig.ui.panel.ok._released, 0);
            EXPECT_EQ(rig.ui.screen, BndScreen::Over);
            EXPECT_EQ(rig.ui.scores, rig.view.scores);
            EXPECT_EQ(rig.probe.Notes(), "released");

            EXPECT_EQ(rig.Counts(0).calls, 1U);
            EXPECT_EQ(rig.Counts(1).calls, 1U);
            EXPECT_EQ(rig.Counts(2).calls, 2U);
            EXPECT_EQ(rig.Counts(1).skips, 0U);
        }

        TEST(BindingsRunnerTest, TheBindingsOfAnEventRunInDocumentOrderWhateverOtherListenersDo) {
            EventSubscriptions earlier;
            ASSERT_TRUE(earlier.Subscribe("BndScored", [](const EventView&) {}).has_value());
            RunRig rig(R"(<bindings>
                <binding on="BndScored" call="probe.Note" args="'a'"/>
                <binding on="ActionEvent" call="probe.Note" args="'x'"/>
                <binding on="BndScored" call="probe.Note" args="'b'"/>
                <binding on="BndScored" call="probe.Note" args="'c'"/>
            </bindings>)");
            int32_t heard = 0;
            EventSubscriptions later;
            ASSERT_TRUE(later.Subscribe("BndScored", [&heard](const EventView&) { ++heard; }).has_value());

            BndScored::Emit(1, "one"_intern);
            // A listener that leaves moves another into its place in the channel
            earlier.UnsubscribeAll();
            BndScored::Emit(2, "two"_intern);
            EXPECT_EQ(rig.probe.Notes(), "a b c a b c");
            EXPECT_EQ(heard, 2);
        }

        TEST(BindingsRunnerTest, ALevelIsAskedForAtEveryUseAndOneWithNoObjectOfItsTypeSkips) {
            RunRig rig(R"(<bindings>
                <binding on="BndScored" when="view.count == 0" call="probe.Note" args="'read'"/>
                <binding on="BndScored" call="ui.Open"/>
            </bindings>)");
            LogRecorder log;

            rig.host.objects[kViewLevel] = {};
            BndScored::Emit(1, "one"_intern);
            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(rig.probe.Notes(), "");
            EXPECT_EQ(rig.ui.opened, 2);
            EXPECT_EQ(rig.Counts(0).skips, 2U);
            EXPECT_EQ(Warnings(log, "binding #1: skipped, there is no object at the level 'view'"), 1U);

            // An object of another type is none
            rig.host.objects[kViewLevel] = TypedRef::Of(rig.view);
            rig.host.objects[kUiLevel] = TypedRef::Of(rig.view);
            BndScored::Emit(1, "one"_intern);
            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(rig.probe.Notes(), "read read");
            EXPECT_EQ(rig.ui.opened, 2);
            EXPECT_EQ(rig.Counts(1).skips, 2U);
            EXPECT_EQ(Warnings(log, "the object is a 'BndFacts', which is not a 'BndUi'"), 1U);

            BndUi other;
            rig.host.objects[kUiLevel] = TypedRef::Of(other);
            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(other.opened, 1);
        }

        TEST(BindingsRunnerTest, AConstObjectGetsItsConstMethodsOnly) {
            RunRig rig(R"(<bindings>
                <binding on="BndScored" call="probe.Note" args="'changed'"/>
                <binding on="BndScored" call="probe.Look"/>
                <binding on="ui.panel.ok.pressed" call="probe.Look"/>
            </bindings>)");
            LogRecorder log;
            rig.host.objects[kProbeLevel] = TypedRef::Of(std::as_const(rig.probe));
            rig.host.objects[kUiLevel] = TypedRef::Of(std::as_const(rig.ui));

            rig.runner->Refresh();
            rig.runner->Refresh();
            BndScored::Emit(1, "one"_intern);
            BndScored::Emit(1, "one"_intern);
            Press(rig.ui.panel.ok._pressed, 1);
            EXPECT_EQ(rig.probe.Notes(), "");
            EXPECT_EQ(rig.probe.looks, 2);
            EXPECT_EQ(rig.Counts(0).skips, 2U);
            EXPECT_EQ(Warnings(log, "the method 'Note' changes its object"), 1U);
            EXPECT_EQ(Warnings(log, "the event 'pressed' of the level 'ui' is not listened to"), 1U);
        }

        TEST(BindingsRunnerTest, AMissingLevelAndAConstObjectOfOneRuleAreWarnedOfApart) {
            RunRig rig(R"(<bindings><binding on="BndScored" call="probe.Note" args="'changed'"/></bindings>)");
            LogRecorder log;

            rig.host.objects[kProbeLevel] = {};
            BndScored::Emit(1, "one"_intern);
            rig.host.objects[kProbeLevel] = TypedRef::Of(std::as_const(rig.probe));
            BndScored::Emit(1, "one"_intern);

            EXPECT_EQ(Warnings(log, "there is no object at the level 'probe'"), 1U);
            EXPECT_EQ(Warnings(log, "the method 'Note' changes its object"), 1U);
        }

        TEST(BindingsRunnerTest, ASubscriptionToAnObjectFollowsTheObjectOfTheLevel) {
            RunRig rig(R"(<bindings><binding on="ui.panel.ok.pressed" call="probe.Note" args="'pressed'"/></bindings>)");
            Optional<BndUi> first;
            BndUi second;
            const auto count = [&rig] { return rig.Counts(0).calls; };

            rig.host.objects[kUiLevel] = {};
            rig.runner->Refresh();
            first.emplace();
            Press(first->panel.ok._pressed, 1);
            EXPECT_EQ(count(), 0U);

            rig.host.objects[kUiLevel] = TypedRef::Of(*first);
            rig.runner->Refresh();
            rig.runner->Refresh();
            Press(first->panel.ok._pressed, 1);
            EXPECT_EQ(count(), 1U);

            rig.host.objects[kUiLevel] = TypedRef::Of(second);
            rig.runner->Refresh();
            Press(first->panel.ok._pressed, 1);
            Press(second.panel.ok._pressed, 1);
            EXPECT_EQ(count(), 2U);

            // Another object at the address of one that died: only the lost subscription tells them apart
            rig.host.objects[kUiLevel] = TypedRef::Of(*first);
            rig.runner->Refresh();
            first.reset();
            first.emplace();
            rig.host.objects[kUiLevel] = TypedRef::Of(*first);
            rig.runner->Refresh();
            Press(first->panel.ok._pressed, 1);
            EXPECT_EQ(count(), 3U);

            rig.host.objects[kUiLevel] = {};
            rig.runner->Refresh();
            Press(first->panel.ok._pressed, 1);
            EXPECT_EQ(count(), 3U);
        }

        TEST(BindingsRunnerTest, AMissingLevelIsAskedForOnceByARefreshAndByAnUpdate) {
            RunRig rig(R"(
                <bindings>
                    <binding on="ui.panel.ok.pressed" call="probe.Note" args="'pressed'"/>
                    <binding on="ui.panel.ok.released" call="probe.Note" args="'released'"/>
                </bindings>
                <machines>
                    <machine id="a" initial="s"><states><state id="s"><enter><action call="ui.Open"/></enter></state></states></machine>
                    <machine id="b" initial="s"><states><state id="s"><enter><action call="ui.Open"/></enter></state></states></machine>
                </machines>)");
            rig.host.objects[kUiLevel] = {};
            for (int32_t i = 0; i < 2; ++i) {
                rig.host.asked = {};
                rig.runner->Refresh();
                EXPECT_EQ(rig.host.asked[kUiLevel], 1U);
                rig.runner->Update();
                EXPECT_EQ(rig.host.asked[kUiLevel], 2U);
            }

            rig.host.objects[kUiLevel] = TypedRef::Of(rig.ui);
            rig.runner->Refresh();
            rig.runner->Update();
            EXPECT_EQ(rig.ui.opened, 2);
            Press(rig.ui.panel.ok._pressed, 1);
            EXPECT_EQ(rig.probe.Notes(), "pressed");
        }

        TEST(BindingsRunnerTest, ACallOfAnUpdateMayMakeTheObjectThatWasMissing) {
            RunRig rig(R"(<machines>
                <machine id="early" initial="s"><states><state id="s"><enter><action call="ui.Open"/></enter></state></states></machine>
                <machine id="maker" initial="s"><states><state id="s"><enter><action call="probe.Note" args="'make'"/></enter></state></states></machine>
                <machine id="late" initial="s"><states><state id="s"><enter><action call="ui.Open"/></enter></state></states></machine>
            </machines>)");
            rig.host.objects[kUiLevel] = {};
            rig.probe.hook = [&rig](PoolString) { rig.host.objects[kUiLevel] = TypedRef::Of(rig.ui); };

            rig.runner->Update();
            EXPECT_EQ(rig.Machine(0).started, false);
            EXPECT_EQ(rig.Machine(2).started, true);
            EXPECT_EQ(rig.ui.opened, 1);
        }

        TEST(BindingsRunnerTest, TheSimulationEventOfASceneIsNotRefused) {
            RunRig rig(R"(<bindings><binding on="SceneSimulationEvent" call="ui.Open"/></bindings>)");
            EXPECT_EQ(rig.runner->Bindings().bindings.size(), 1U);
        }

        TEST(BindingsRunnerTest, ACallThatEmitsTheEventItAnswersStopsAtABoundWithOneError) {
            RunRig rig(R"(<bindings><binding on="BndScored" call="probe.Note" args="'again'"/></bindings>)");
            rig.probe.hook = [](PoolString) { BndScored::Emit(1, "more"_intern); };
            LogRecorder log;

            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(rig.probe.notes.size(), kMaxBindingDepth);
            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(rig.probe.notes.size(), 2 * kMaxBindingDepth);
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {"Bindings 'run.xml'", "deliveries are inside one another"}), 1U);
        }

        TEST(BindingsRunnerTest, ACallThatDestroysTheSourceOfItsEventEndsTheDelivery) {
            RunRig rig(R"(<bindings>
                <binding on="ui.panel.ok.pressed" call="probe.Note" args="'first'"/>
                <binding on="ui.panel.ok.pressed" call="probe.Note" args="'second'"/>
            </bindings>)");
            auto source = MakeUnique<BndUi>();
            rig.host.objects[kUiLevel] = TypedRef::Of(*source);
            rig.runner->Refresh();
            rig.probe.hook = [&](PoolString) {
                rig.host.objects[kUiLevel] = {};
                source.reset();
            };

            Press(source->panel.ok._pressed, 1);
            EXPECT_EQ(rig.probe.Notes(), "first");
            EXPECT_EQ(rig.Counts(1).skips, 0U);
        }

        TEST(BindingsRunnerTest, ACallMayDetachOrDropTheRunnerAndOtherSubscribersHearOn) {
            for (const bool detach : {true, false}) {
                SCOPED_TRACE(detach ? "detached and dropped" : "dropped only");
                int32_t heard = 0;
                EventSubscriptions earlier;
                ASSERT_TRUE(earlier.Subscribe("BndScored", [&heard](const EventView&) { ++heard; }).has_value());
                RunRig rig(R"(<bindings>
                    <binding on="BndScored" call="probe.Note" args="'first'"/>
                    <binding on="BndScored" call="probe.Note" args="'second'"/>
                </bindings>)");
                EventSubscriptions later;
                ASSERT_TRUE(later.Subscribe("BndScored", [&heard](const EventView&) { ++heard; }).has_value());
                rig.probe.hook = [&rig, detach](PoolString) {
                    if (detach) {
                        rig.runner->Detach();
                    }
                    rig.runner.Reset();
                };

                BndScored::Emit(1, "one"_intern);
                BndScored::Emit(2, "two"_intern);
                EXPECT_EQ(rig.probe.Notes(), "first");
                EXPECT_EQ(heard, 4);
            }
        }

        TEST(BindingsRunnerTest, NothingIsCalledWhileTheHostSaysEventsDoNotCount) {
            RunRig rig(R"(<bindings>
                <binding on="BndScored" call="probe.Note" args="'first'"/>
                <binding on="BndScored" call="probe.Note" args="'second'"/>
            </bindings>)");
            rig.host.counts = false;
            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(rig.probe.Notes(), "");

            rig.host.counts = true;
            rig.probe.hook = [&rig](PoolString) { rig.host.counts = false; };
            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(rig.probe.Notes(), "first");
            EXPECT_EQ(rig.Counts(1).calls, 0U);
        }

        TEST(BindingsRunnerTest, TheSourcesOfLevelsAreNotThoseOfThePanels) {
            BndUi ui;
            const PanelSourceHandle handle = GetBindingSources().Register("bndSource", [&ui] { return TypedRef::Of(ui); });
            EXPECT_EQ(GetBindingSources().Find("bndSource").object, &ui);
            EXPECT_FALSE(PanelDataSources::GetInstance().Contains("bndSource"));
        }

        TEST(BindingsRunnerTest, ASteadyDeliveryAllocatesNothing) {
            RunRig rig(R"(<bindings>
                <binding on="ActionEvent" when="event.action == 'Options'" call="ui.Open"/>
                <binding on="BndScored" when="event.points > view.count" call="ui.SetNumber" args="event.who, event.points + view.count"/>
                <binding on="ui.panel.ok.pressed" call="ui.SetTitle" args="event.label"/>
                <binding on="ui.panel.ok.pressed" call="ui.panel.ok.Flash" args="event.times"/>
            </bindings>)");
            BndPress press;
            press.times = 2;
            press.label = "short";
            const PoolString action = "Options"_intern;
            const PoolString who = "one"_intern;
            const auto round = [&] {
                rig.runner->Refresh();
                InputEvents::ActionEvent::Emit(action);
                BndScored::Emit(7, who);
                rig.ui.panel.ok._pressed.Emit(press);
            };
            round();
            ExpectNoAllocations(round);
            EXPECT_EQ(rig.ui.panel.ok.flashed, 4);
        }

    }  // namespace

}  // namespace BECore::Tests
