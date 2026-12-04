// The state machines of a bindings document (BECore/Bindings): what refuses one, and how it moves when events and updates arrive, also from inside its own actions.

#include <BECore/BindingsRunTestSupport.h>
#include <BECore/Logger/LogEvent.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Events/InputEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace BindingsData;

    namespace {

        Vector<String> Problems(StringView body) {
            XmlDeserializer reader;
            const String text = Format(R"(<Bindings><context probe="BndProbe" ui="BndUi" view="BndFacts"/>{}</Bindings>)", body);
            EXPECT_TRUE(reader.LoadFromString(text)) << text.c_str();
            const auto linked = ReadBindings(reader, "run.xml");
            return linked.has_value() ? Vector<String>() : linked.error();
        }

        /// One problem says every one of @p words
        void ExpectProblem(const Vector<String>& problems, const Vector<StringView>& words) {
            for (const String& problem : problems) {
                const auto said = [&problem](StringView word) { return StringView(problem).find(word) != StringView::npos; };
                if (eastl::all_of(words.begin(), words.end(), said)) {
                    return;
                }
            }
            String all;
            for (const String& problem : problems) {
                all += problem;
                all += '\n';
            }
            ADD_FAILURE() << "no problem says '" << String(words.front()).c_str() << "' and the rest, among:\n" << all.c_str();
        }

        /// `started state transitions`, or `waiting`
        String Where(const RunRig& rig, size_t machine = 0) {
            const BindingMachineStatus status = rig.Machine(machine);
            return status.started ? Format("{} {}", status.state.ToStringView(), status.transitions) : String("waiting");
        }

        TEST(BindingsMachineTest, AMachineWhoseStatesDoNotHoldTogetherIsRefused) {
            const Vector<String> problems = Problems(R"(<machines>
                <machine initial="a"><states><state id="a"/></states></machine>
                <machine id="twice" initial="a"><states><state id="a"/></states></machine>
                <machine id="twice" initial="a"><states><state id="a"/></states></machine>
                <machine id="empty" initial="a"/>
                <machine id="lost"><states><state id="menu"/></states></machine>
                <machine id="m" initial="menus"><states>
                    <state id="menu"><transitions>
                        <transition to="gone" when="view.over"/>
                        <transition when="view.over"/>
                        <transition to="menu"/>
                    </transitions></state>
                    <state id="menu"/>
                    <state/>
                </states></machine>
            </machines>)");
            EXPECT_EQ(problems.size(), 10U);
            ExpectProblem(problems, {"Bindings 'run.xml': machine #1: ", "has no 'id'"});
            ExpectProblem(problems, {"machine 'twice': ", "an earlier machine has this id"});
            ExpectProblem(problems, {"machine 'empty': ", "has no state"});
            ExpectProblem(problems, {"machine 'lost': ", "has no 'initial'"});
            ExpectProblem(problems, {"machine 'm': ", "initial: there is no state 'menus'", "menu"});
            ExpectProblem(problems, {"machine 'm', state 'menu', transition #1: ", "to: there is no state 'gone'"});
            ExpectProblem(problems, {"machine 'm', state 'menu', transition #2: ", "has no 'to'"});
            ExpectProblem(problems, {"machine 'm', state 'menu', transition #3: ", "neither 'on' nor 'when'"});
            ExpectProblem(problems, {"machine 'm', state 'menu': ", "an earlier state has this id"});
            ExpectProblem(problems, {"machine 'm', state #3: ", "has no 'id'"});
        }

        TEST(BindingsMachineTest, WhatRefusesABindingRefusesAnActionAndATransitionUnderItsName) {
            const Vector<String> problems = Problems(R"(<machines><machine id="m" initial="s"><states><state id="s">
                    <enter>
                        <action call="ui.Opne"/>
                        <action/>
                        <action call="ui.panel.ok.Flash" args="event.times"/>
                    </enter>
                    <exit><action call="ui.panel.ok.Flash" args="1, 2"/></exit>
                    <transitions>
                        <transition to="s" on="BndNothing" when="event.points > 0"/>
                        <transition to="s" on="BndScored" when="event.point > 0"/>
                        <transition to="s" when="event.points > 0"/>
                    </transitions>
                </state></states></machine></machines>)");
            EXPECT_EQ(problems.size(), 7U);
            ExpectProblem(problems, {"machine 'm', state 's', enter action #1: call: ", "no method 'Opne'"});
            ExpectProblem(problems, {"machine 'm', state 's', enter action #2: ", "has no 'call'"});
            ExpectProblem(problems, {"machine 'm', state 's', enter action #3: args, parameter 'times': ", "event"});
            ExpectProblem(problems, {"machine 'm', state 's', exit action #1: args: ", "takes 1 argument(s)"});
            ExpectProblem(problems, {"machine 'm', state 's', transition #1: on: ", "BndNothing"});
            ExpectProblem(problems, {"machine 'm', state 's', transition #2: when: ", "point"});
            ExpectProblem(problems, {"machine 'm', state 's', transition #3: when: ", "event"});
        }

        TEST(BindingsMachineTest, TheLevelOfTheEventNeedsRoomOnlyWhenATransitionHasAnEvent) {
            const auto read = [](StringView transition) {
                XmlDeserializer reader;
                const String text = Format(R"(<Bindings>
                    <context a="BndUi" b="BndUi" c="BndUi" d="BndUi" e="BndUi" f="BndUi" g="BndUi" view="BndFacts"/>
                    <machines><machine id="m" initial="s"><states><state id="s"><transitions>{}</transitions></state></states></machine></machines>
                </Bindings>)",
                                           transition);
                EXPECT_TRUE(reader.LoadFromString(text)) << text.c_str();
                return ReadBindings(reader, "run.xml");
            };
            EXPECT_TRUE(read(R"(<transition to="s" when="view.over"/>)").has_value());
            const auto refused = read(R"(<transition to="s" on="BndScored"/>)");
            ASSERT_FALSE(refused.has_value());
            ExpectProblem(refused.error(), {"context: ", "there is no room for the level 'event'"});
        }

        TEST(BindingsMachineTest, AMachineStartsAtTheFirstUpdateThatFindsEveryLevelItUses) {
            RunRig rig(R"(<machines><machine id="m" initial="menu"><states>
                <state id="menu">
                    <enter><action call="probe.Note" args="'menu'"/></enter>
                    <transitions><transition to="over" when="view.over"/></transitions>
                </state>
                <state id="over"/>
            </states></machine></machines>)");
            rig.host.objects[kViewLevel] = {};
            EXPECT_FALSE(rig.runner->Update());
            EXPECT_EQ(Where(rig), "waiting");

            rig.host.objects[kViewLevel] = TypedRef::Of(rig.view);
            rig.host.counts = false;
            EXPECT_FALSE(rig.runner->Update());
            EXPECT_EQ(Where(rig), "waiting");

            rig.host.counts = true;
            rig.view.over = true;
            // The start is a step of its own: the new state is polled by the next update
            EXPECT_TRUE(rig.runner->Update());
            EXPECT_EQ(Where(rig), "menu 0");
            EXPECT_EQ(rig.probe.Notes(), "menu");
            EXPECT_TRUE(rig.runner->Update());
            EXPECT_EQ(Where(rig), "over 1");
            EXPECT_FALSE(rig.runner->Update());
        }

        TEST(BindingsMachineTest, AnEventTakesTheFirstTransitionThatHoldsAfterTheBindingsOfTheEvent) {
            RunRig rig(R"(
                <bindings><binding on="BndScored" call="probe.Note" args="'binding'"/></bindings>
                <machines><machine id="m" initial="a"><states>
                    <state id="a">
                        <exit><action call="probe.Note" args="'a.exit'"/></exit>
                        <transitions>
                            <transition to="c" on="BndScored" when="event.points > view.count + 10"/>
                            <transition to="b" on="BndScored" when="event.points > view.count"/>
                            <transition to="c" on="BndScored"/>
                        </transitions>
                    </state>
                    <state id="b">
                        <enter>
                            <action call="probe.Note" args="'b.enter'"/>
                            <action when="view.over" call="probe.Note" args="'b.over'"/>
                            <action call="probe.Note" args="'b.done'"/>
                        </enter>
                        <transitions><transition to="a" on="BndScored"/></transitions>
                    </state>
                    <state id="c"/>
                </states></machine></machines>)");
            rig.view.count = 3;
            BndScored::Emit(5, "early"_intern);
            EXPECT_EQ(Where(rig), "waiting");
            EXPECT_TRUE(rig.runner->Update());
            rig.probe.notes.clear();

            BndScored::Emit(5, "one"_intern);
            EXPECT_EQ(Where(rig), "b 1");
            EXPECT_EQ(rig.probe.Notes(), "binding a.exit b.enter b.done");
            // The update tells of a move that an event made, once
            EXPECT_TRUE(rig.runner->Update());
            EXPECT_FALSE(rig.runner->Update());

            BndScored::Emit(5, "two"_intern);
            EXPECT_EQ(Where(rig), "a 2");
            BndScored::Emit(1, "low"_intern);
            EXPECT_EQ(Where(rig), "c 3");
        }

        TEST(BindingsMachineTest, AnUpdateTakesOneTransitionSoACycleOfConditionsEnds) {
            RunRig rig(R"(<machines><machine id="m" initial="a"><states>
                <state id="a">
                    <enter><action call="probe.Note" args="'a'"/></enter>
                    <transitions><transition to="b" when="probe.ready"/></transitions>
                </state>
                <state id="b">
                    <enter><action call="probe.Note" args="'b'"/></enter>
                    <transitions><transition to="a" when="probe.ready"/></transitions>
                </state>
            </states></machine></machines>)");
            for (int32_t i = 0; i < 4; ++i) {
                EXPECT_TRUE(rig.runner->Update());
            }
            EXPECT_EQ(rig.probe.Notes(), "a b a b");
            rig.probe.ready = false;
            EXPECT_FALSE(rig.runner->Update());
            EXPECT_EQ(Where(rig), "b 3");
        }

        TEST(BindingsMachineTest, ATransitionToItsOwnStateLeavesAndEntersIt) {
            RunRig rig(R"(<machines><machine id="m" initial="a"><states><state id="a">
                <enter><action call="probe.Note" args="'in'"/></enter>
                <exit><action call="probe.Note" args="'out'"/></exit>
                <transitions><transition to="a" on="BndScored"/></transitions>
            </state></states></machine></machines>)");
            rig.runner->Update();
            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(rig.probe.Notes(), "in out in");
            EXPECT_EQ(Where(rig), "a 1");
        }

        TEST(BindingsMachineTest, AnEventOfAnEnterActionMovesTheMachineAndEndsTheEntering) {
            RunRig rig(R"(<machines><machine id="m" initial="a"><states>
                <state id="a"><transitions><transition to="b" on="BndScored"/></transitions></state>
                <state id="b">
                    <enter>
                        <action call="probe.Note" args="'emit'"/>
                        <action call="probe.Note" args="'late'"/>
                    </enter>
                    <exit><action call="probe.Note" args="'b.exit'"/></exit>
                    <transitions><transition to="c" on="ActionEvent"/></transitions>
                </state>
                <state id="c"><enter><action call="probe.Note" args="'c'"/></enter></state>
            </states></machine></machines>)");
            rig.probe.hook = [](PoolString text) {
                if (text.ToStringView() == "emit") {
                    InputEvents::ActionEvent::Emit("Next"_intern);
                }
            };
            rig.runner->Update();
            BndScored::Emit(1, "one"_intern);
            EXPECT_EQ(rig.probe.Notes(), "emit b.exit c");
            EXPECT_EQ(Where(rig), "c 2");
        }

        TEST(BindingsMachineTest, AMachineThatIsLeavingAStateTakesNoEventAndCountsIt) {
            RunRig rig(R"(<machines>
                <machine id="leaver" initial="a"><states>
                    <state id="a">
                        <exit><action call="probe.Note" args="'emit'"/></exit>
                        <transitions>
                            <transition to="b" on="ActionEvent"/>
                            <transition to="c" on="BndScored"/>
                        </transitions>
                    </state>
                    <state id="b"/>
                    <state id="c"/>
                </states></machine>
                <machine id="other" initial="a"><states>
                    <state id="a"><transitions><transition to="b" on="BndScored"/></transitions></state>
                    <state id="b"/>
                </states></machine>
            </machines>)");
            rig.probe.hook = [](PoolString) {
                BndScored::Emit(1, "one"_intern);
                BndScored::Emit(2, "two"_intern);
            };
            rig.runner->Update();
            LogRecorder log;

            InputEvents::ActionEvent::Emit("Go"_intern);
            EXPECT_EQ(Where(rig), "b 1");
            EXPECT_EQ(Where(rig, 1), "b 1");
            EXPECT_EQ(rig.Machine(0).ignored, 2U);
            EXPECT_EQ(rig.Machine(1).ignored, 0U);
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"machine 'leaver'", "leaving the state 'a'"}), 1U);
        }

        TEST(BindingsMachineTest, ATransitionWhoseConditionHasNoObjectIsNotTaken) {
            RunRig rig(R"(<machines><machine id="m" initial="a"><states>
                <state id="a"><transitions><transition to="b" when="!view.over"/></transitions></state>
                <state id="b"><transitions><transition to="a" when="view.over"/></transitions></state>
            </states></machine></machines>)");
            rig.runner->Update();
            rig.view.over = true;
            rig.host.objects[kViewLevel] = {};
            LogRecorder log;
            EXPECT_FALSE(rig.runner->Update());
            EXPECT_FALSE(rig.runner->Update());
            EXPECT_EQ(Where(rig), "a 0");
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"machine 'm', state 'a', transition #1", "no object at the level 'view'"}), 1U);
        }

        TEST(BindingsMachineTest, AnActionMayDropTheRunnerAndNothingIsCalledAfterIt) {
            // Each text is a place to drop it at: while a state is entered at the start, left and entered
            for (const StringView at : {StringView("a.enter"), StringView("a.exit"), StringView("b.enter")}) {
                SCOPED_TRACE(String(at).c_str());
                RunRig rig(R"(<machines>
                    <machine id="m" initial="a"><states>
                        <state id="a">
                            <enter><action call="probe.Note" args="'a.enter'"/></enter>
                            <exit><action call="probe.Note" args="'a.exit'"/></exit>
                            <transitions><transition to="b" when="probe.ready"/></transitions>
                        </state>
                        <state id="b"><enter><action call="probe.Note" args="'b.enter'"/></enter></state>
                    </states></machine>
                    <machine id="next" initial="a"><states><state id="a"><enter><action call="probe.Note" args="'next'"/></enter></state></states></machine>
                </machines>)");
                rig.probe.ready = false;
                rig.probe.hook = [&rig, at](PoolString text) {
                    if (text.ToStringView() == at) {
                        rig.runner.Reset();
                    }
                };
                rig.runner->Update();
                rig.probe.ready = true;
                if (rig.runner) {
                    rig.runner->Update();
                }
                EXPECT_FALSE(rig.runner);
                EXPECT_EQ(Back(rig.probe.notes).ToStringView(), at);
            }
        }

        TEST(BindingsMachineTest, ASourceThatDiesInATransitionEndsTheDeliveryAfterTheTransition) {
            RunRig rig(R"(<machines>
                <machine id="first" initial="a"><states>
                    <state id="a">
                        <exit><action call="probe.Note" args="'die'"/></exit>
                        <transitions><transition to="b" on="ui.panel.ok.pressed"/></transitions>
                    </state>
                    <state id="b"><enter><action call="probe.Note" args="'entered'"/></enter></state>
                </states></machine>
                <machine id="second" initial="a"><states>
                    <state id="a"><transitions><transition to="b" on="ui.panel.ok.pressed" when="event.times > 0"/></transitions></state>
                    <state id="b"/>
                </states></machine>
            </machines>)");
            auto source = MakeUnique<BndUi>();
            rig.host.objects[kUiLevel] = TypedRef::Of(*source);
            rig.runner->Refresh();
            rig.runner->Update();
            rig.probe.hook = [&](PoolString text) {
                if (text.ToStringView() == "die") {
                    rig.host.objects[kUiLevel] = {};
                    source.reset();
                }
            };
            BndPress press;
            press.times = 1;
            source->panel.ok._pressed.Emit(press);
            EXPECT_EQ(rig.probe.Notes(), "die entered");
            EXPECT_EQ(Where(rig), "b 1");
            EXPECT_EQ(Where(rig, 1), "a 0");
        }

        TEST(BindingsMachineTest, ASteadyUpdateAndAnEventNoTransitionTakesAllocateNothing) {
            RunRig rig(R"(<machines><machine id="m" initial="a"><states>
                <state id="a">
                    <transitions>
                        <transition to="b" when="view.count > 100"/>
                        <transition to="b" on="BndScored" when="event.points > view.count + 100"/>
                    </transitions>
                </state>
                <state id="b"/>
            </states></machine></machines>)");
            const PoolString who = "one"_intern;
            const auto frame = [&] {
                rig.runner->Refresh();
                rig.runner->Update();
                BndScored::Emit(1, who);
            };
            frame();
            frame();
            ExpectNoAllocations(frame);
            EXPECT_EQ(Where(rig), "a 0");
        }

    }  // namespace

}  // namespace BECore::Tests
