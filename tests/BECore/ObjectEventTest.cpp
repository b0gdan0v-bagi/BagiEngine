#include <BECore/Reflection/ObjectEvent.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <type_traits>
#include <utility>

namespace BECore::Tests {

    // The listeners of one event member, driven without reflection: plain payload, raw invokers.

    namespace {
        struct Ping {
            int value = 0;
        };

        using PingEvent = ObjectEvent<Ping>;

        struct Probe {
            int id = 0;
            Vector<int>* log = nullptr;
            ObjectEventLink* link = nullptr;        // reset by ResetSelf
            ObjectEventLink* other = nullptr;       // reset or bound by the handler
            UniquePtr<PingEvent>* owner = nullptr;  // destroyed by DestroyOwner
            PingEvent* emitAgain = nullptr;         // emitted again once by DestroyOwner
            PingEvent* target = nullptr;            // the channel BindOther binds `other` to, once
        };

        // Different bodies on purpose: identical functions may be folded by a linker.
        void LogId(void* instance, const void*) {
            auto* probe = static_cast<Probe*>(instance);
            probe->log->push_back(probe->id);
        }

        void LogValue(void* instance, const void* payload) {
            auto* probe = static_cast<Probe*>(instance);
            probe->log->push_back(static_cast<const Ping*>(payload)->value);
        }

        void ResetSelf(void* instance, const void*) {
            auto* probe = static_cast<Probe*>(instance);
            probe->log->push_back(probe->id);
            probe->link->Reset();
        }

        void ResetOther(void* instance, const void*) {
            auto* probe = static_cast<Probe*>(instance);
            probe->log->push_back(probe->id);
            probe->other->Reset();
        }

        void BindOther(void* instance, const void*) {
            auto* probe = static_cast<Probe*>(instance);
            probe->log->push_back(probe->id);
            if (probe->target != nullptr) {
                std::exchange(probe->target, nullptr)->Channel().Connect(*probe->other, probe, &LogId);
            }
        }

        // The first call emits again (the nested dispatch comes back here and destroys the owner); the log says
        // what ran after the owner was gone.
        void DestroyOwner(void* instance, const void*) {
            auto* probe = static_cast<Probe*>(instance);
            probe->log->push_back(probe->id);
            if (probe->emitAgain != nullptr) {
                PingEvent* event = std::exchange(probe->emitAgain, nullptr);
                event->Emit({});
                probe->log->push_back(probe->id + 100);
                return;
            }
            probe->owner->reset();
        }

        void DestroyOwnerAtOnce(void* instance, const void*) {
            auto* probe = static_cast<Probe*>(instance);
            probe->log->push_back(probe->id);
            probe->owner->reset();
        }

        // Probes 1..3 on one channel, connected in the order of the ids.
        struct ThreeLinks {
            Vector<int> log;
            PingEvent event;
            Probe a{.id = 1, .log = &log};
            Probe b{.id = 2, .log = &log};
            Probe c{.id = 3, .log = &log};
            ObjectEventLink la;
            ObjectEventLink lb;
            ObjectEventLink lc;

            ThreeLinks() {
                event.Channel().Connect(la, &a, &LogId);
                event.Channel().Connect(lb, &b, &LogId);
                event.Channel().Connect(lc, &c, &LogId);
            }
        };
    }  // namespace

    static_assert(!std::is_copy_constructible_v<ObjectEventLink>);
    static_assert(!std::is_move_constructible_v<ObjectEventLink>);
    static_assert(!std::is_copy_constructible_v<ObjectEventChannel>);
    static_assert(std::is_copy_constructible_v<PingEvent> && std::is_nothrow_move_constructible_v<PingEvent>);

    TEST(ObjectEventTest, CompileTimeChecks) {
        SUCCEED() << "The static_asserts above are the check";
    }

    TEST(ObjectEventTest, EmitCallsFromTheLastConnectedToTheFirstAndPassesThePayload) {
        ThreeLinks t;

        t.event.Emit({});
        EXPECT_EQ(t.log, (Vector<int>{3, 2, 1}));

        Vector<int> values;
        Probe reader{.log = &values};
        PingEvent event;
        ObjectEventLink link;
        event.Channel().Connect(link, &reader, &LogValue);
        event.Emit({42});
        EXPECT_EQ(values, (Vector<int>{42}));
    }

    TEST(ObjectEventTest, ResetAndTheLinksDestructorEndTheSubscription) {
        ThreeLinks t;

        t.lb.Reset();
        EXPECT_FALSE(t.lb.IsBound());
        t.lb.Reset();  // twice: no-op
        t.event.Emit({});
        // [a, b, c] -> b leaves, c takes its slot -> [a, c]
        EXPECT_EQ(t.log, (Vector<int>{3, 1}));

        t.log.clear();
        {
            ObjectEventLink scoped;
            t.event.Channel().Connect(scoped, &t.b, &LogId);
            EXPECT_EQ(t.event.Channel().ListenerCount(), 3u);
        }
        EXPECT_EQ(t.event.Channel().ListenerCount(), 2u);
        t.event.Emit({});
        EXPECT_EQ(t.log, (Vector<int>{3, 1}));
    }

    TEST(ObjectEventTest, TheChannelsDestructorUnbindsTheLinksThatOutliveIt) {
        Vector<int> log;
        Probe probe{.id = 7, .log = &log};
        ObjectEventLink link;
        {
            PingEvent event;
            event.Channel().Connect(link, &probe, &LogId);
            EXPECT_TRUE(link.IsBound());
        }

        EXPECT_FALSE(link.IsBound());
        link.Reset();  // the channel is gone: must not touch it
        EXPECT_TRUE(log.empty());
    }

    TEST(ObjectEventTest, TheLinkCanBeBoundAgainAfterItsChannelDied) {
        Vector<int> log;
        Probe probe{.id = 7, .log = &log};
        ObjectEventLink link;
        {
            PingEvent first;
            first.Channel().Connect(link, &probe, &LogId);
        }
        PingEvent second;
        second.Channel().Connect(link, &probe, &LogId);

        second.Emit({});

        EXPECT_EQ(log, (Vector<int>{7}));
    }

    TEST(ObjectEventTest, ConnectingABoundLinkMovesItToTheNewChannel) {
        Vector<int> log;
        Probe probe{.id = 7, .log = &log};
        PingEvent first;
        PingEvent second;
        ObjectEventLink link;
        first.Channel().Connect(link, &probe, &LogId);

        second.Channel().Connect(link, &probe, &LogId);
        first.Emit({});
        EXPECT_TRUE(log.empty());
        second.Emit({});

        EXPECT_EQ(log, (Vector<int>{7}));
        EXPECT_EQ(first.Channel().ListenerCount(), 0u);
    }

    TEST(ObjectEventTest, TwoChannelsAreIndependent) {
        ThreeLinks t;
        Vector<int> otherLog;
        Probe other{.id = 9, .log = &otherLog};
        PingEvent otherEvent;
        ObjectEventLink link;
        otherEvent.Channel().Connect(link, &other, &LogId);

        otherEvent.Emit({});

        EXPECT_EQ(otherLog, (Vector<int>{9}));
        EXPECT_TRUE(t.log.empty());
    }

    TEST(ObjectEventTest, AHandlerMayResetItsOwnLinkAndTheOthersStillRun) {
        ThreeLinks t;
        t.c.link = &t.lc;
        t.lc.Reset();
        t.event.Channel().Connect(t.lc, &t.c, &ResetSelf);

        t.event.Emit({});
        EXPECT_EQ(t.log, (Vector<int>{3, 2, 1}));

        t.log.clear();
        t.event.Emit({});
        EXPECT_EQ(t.log, (Vector<int>{2, 1})) << "the reset listener is gone after the dispatch";
    }

    TEST(ObjectEventTest, AListenerBoundByAHandlerIsCalledFromTheNextEmit) {
        ThreeLinks t;
        ObjectEventLink late;
        t.c.other = &late;
        t.c.target = &t.event;
        t.lc.Reset();
        t.event.Channel().Connect(t.lc, &t.c, &BindOther);

        t.event.Emit({});
        EXPECT_EQ(t.log, (Vector<int>{3, 2, 1}));

        t.log.clear();
        t.event.Emit({});
        EXPECT_EQ(t.log, (Vector<int>{3, 3, 2, 1})) << "the new listener is the newest: first";
    }

    TEST(ObjectEventTest, AListenerResetByAnEarlierHandlerIsSkipped) {
        ThreeLinks t;
        t.c.other = &t.la;
        t.lc.Reset();
        t.event.Channel().Connect(t.lc, &t.c, &ResetOther);

        t.event.Emit({});

        EXPECT_EQ(t.log, (Vector<int>{3, 2})) << "a was reset by c before its turn";
        t.log.clear();
        t.event.Emit({});
        EXPECT_EQ(t.log, (Vector<int>{3, 2}));
        EXPECT_EQ(t.event.Channel().ListenerCount(), 2u);
    }

    TEST(ObjectEventTest, AHandlerThatDestroysTheOwnerStopsTheDispatchAndTouchesNothingAfter) {
        Vector<int> log;
        UniquePtr<PingEvent> owner = MakeUnique<PingEvent>();
        Probe first{.id = 1, .log = &log};
        Probe destroyer{.id = 2, .log = &log, .owner = &owner};
        Probe last{.id = 3, .log = &log};
        ObjectEventLink l1;
        ObjectEventLink l2;
        ObjectEventLink l3;
        owner->Channel().Connect(l1, &first, &LogId);
        owner->Channel().Connect(l2, &destroyer, &DestroyOwnerAtOnce);
        owner->Channel().Connect(l3, &last, &LogId);

        owner->Emit({});

        EXPECT_EQ(log, (Vector<int>{3, 2})) << "the listener that was still to run is not called on the dead object";
        EXPECT_FALSE(owner);
        EXPECT_FALSE(l1.IsBound());
        EXPECT_FALSE(l2.IsBound());
        EXPECT_FALSE(l3.IsBound());
        l1.Reset();
    }

    TEST(ObjectEventTest, AnOwnerDestroyedInANestedEmitStopsTheOuterDispatchToo) {
        Vector<int> log;
        UniquePtr<PingEvent> owner = MakeUnique<PingEvent>();
        Probe first{.id = 1, .log = &log};
        Probe destroyer{.id = 2, .log = &log, .owner = &owner, .emitAgain = owner.get()};
        Probe last{.id = 3, .log = &log};
        ObjectEventLink l1;
        ObjectEventLink l2;
        ObjectEventLink l3;
        owner->Channel().Connect(l1, &first, &LogId);
        owner->Channel().Connect(l2, &destroyer, &DestroyOwner);
        owner->Channel().Connect(l3, &last, &LogId);

        owner->Emit({});

        // outer: 3, then 2 emits again; nested: 3, then 2 destroys; 2 logs its end; nobody of 1 runs in either.
        EXPECT_EQ(log, (Vector<int>{3, 2, 3, 2, 102}));
        EXPECT_FALSE(owner);
        EXPECT_FALSE(l1.IsBound());
    }

    TEST(ObjectEventTest, CopyAndMoveMakeAnEmptyChannelAndKeepTheSourcesListeners) {
        ThreeLinks t;

        PingEvent copied(t.event);
        PingEvent moved(std::move(t.event));
        copied.Emit({});
        moved.Emit({});
        EXPECT_TRUE(t.log.empty());

        t.event.Emit({});
        EXPECT_EQ(t.log, (Vector<int>{3, 2, 1})) << "the source still has its listeners";
    }

    TEST(ObjectEventTest, AssignmentKeepsTheTargetsListeners) {
        ThreeLinks t;
        Vector<int> log;
        Probe probe{.id = 9, .log = &log};
        PingEvent source;
        ObjectEventLink link;
        source.Channel().Connect(link, &probe, &LogId);

        t.event = source;
        t.event = std::move(source);
        t.event.Emit({});

        EXPECT_EQ(t.log, (Vector<int>{3, 2, 1}));
        EXPECT_TRUE(log.empty());
        EXPECT_TRUE(link.IsBound());
    }

    TEST(ObjectEventTest, EmitAllocatesNothingAfterWarmUp) {
        ThreeLinks t;
        t.event.Emit({});
        t.log.reserve(16);
        t.log.clear();

        ExpectNoAllocations([&t] {
            t.event.Emit({});
            t.event.Emit({});
        });
    }

}  // namespace BECore::Tests
