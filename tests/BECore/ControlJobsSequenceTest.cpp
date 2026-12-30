// The job registry under random operations: kinds that come, are replaced and go, operations that start and end by every way there is, and cancels of
// every id ever given. The single cases are in ControlJobsTest.cpp; here the invariants hold after every step of a seeded sequence.

#include <BECore/Control/ControlJobs.h>
#include <Common/Printers.h>
#include <Common/SeededSequence.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kSeeds[] = {1, 7, 42, 1234, 99991};
        constexpr size_t kStepsPerSeed = 600;
        constexpr size_t kKinds = 3;
        constexpr StringView kKindNames[kKinds] = {"export", "artgen.run", "scenario"};

        class SequenceKind : public IControlJobKind {
        public:
            uint64_t GetOperation() const override {
                return _operation;
            }

            bool IsRunning() const override {
                return _running;
            }

            void Read(ControlJobReading& reading) override {
                reading.state = _running ? ControlJobState::Running : _outcome;
                reading.text = Format("operation {}", _operation);
            }

            ControlJobLineWindow ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) override {
                for (uint64_t n = from; n < _lines && out.size() < max; ++n) {
                    out.push_back({Format("line {}", n), {}});
                }
                return {0, _lines};
            }

            void Cancel() override {
                cancelledOperations.push_back(_operation);
                if (endsInCancel && _running) {
                    End(ControlJobState::Cancelled);
                }
            }

            void Start() {
                ++_operation;
                _running = true;
                _lines = 0;
            }

            /// @p outcome Running is a kind that ended and did not say how
            void End(ControlJobState outcome) {
                _running = false;
                _outcome = outcome;
            }

            void Print() {
                ++_lines;
            }

            bool endsInCancel = false;
            Vector<uint64_t> cancelledOperations;  // since the registration

        private:
            uint64_t _operation = 0;
            bool _running = false;
            ControlJobState _outcome = ControlJobState::Succeeded;
            uint64_t _lines = 0;
        };

        /// One kind name: two objects, so that a replacement registers another one than the one it replaces
        struct Slot {
            SequenceKind kinds[2];
            size_t current = 0;
            uint64_t registration = 0;  // 0 while no kind has the name
            ControlJobKindHandle handle;

            SequenceKind& Kind() {
                return kinds[current];
            }
        };

        /// What the test saw of one job
        struct Seen {
            String id;
            size_t slot = 0;
            uint64_t registration = 0;
            uint64_t operation = 0;
            ControlJobState state = ControlJobState::Running;
            bool dropped = false;
        };

        struct Tally {
            bool cancelEndedInsideAtAFullList = false;
            bool cancelledAReplacedJob = false;
            bool fullList = false;
        };

        class SequenceRun {
        public:
            SequenceRun(uint64_t seed, Tally& tally) : _seed(seed), _random(seed), _tally(tally) {}

            void Steps() {
                for (size_t step = 0; step < kStepsPerSeed && !::testing::Test::HasFailure(); ++step) {
                    Step();
                }
            }

        private:
            void Note(StringView text) {
                _trace.append(text.data(), text.size());
                _trace += "; ";
            }

            size_t CountFinished() const {
                size_t finished = 0;
                for (const ControlJob* job : _jobs.List()) {
                    finished += job->IsRunning() ? 0 : 1;
                }
                return finished;
            }

            void Step() {
                const size_t index = _random.Below(kKinds);
                Slot& slot = _slots[index];
                const size_t choice = _random.Below(100);
                bool polled = false;
                if (choice < 6) {
                    slot.current = slot.registration != 0 ? 1 - slot.current : slot.current;
                    Note(Format("register {}", index));
                    slot.Kind().cancelledOperations.clear();
                    slot.handle = _jobs.RegisterKind(kKindNames[index], slot.Kind());
                    slot.registration = ++_registrations;
                } else if (choice < 9) {
                    Note(Format("drop {}", index));
                    slot.handle.Reset();
                    slot.registration = 0;
                } else if (choice < 34) {
                    StartAndAdopt(index);
                } else if (choice < 39) {
                    Note(Format("start {} by the person", index));
                    slot.Kind().Start();
                } else if (choice < 57) {
                    constexpr ControlJobState kOutcomes[] = {ControlJobState::Succeeded, ControlJobState::Failed, ControlJobState::Cancelled, ControlJobState::Running};
                    const ControlJobState outcome = _random.Pick(kOutcomes);
                    Note(Format("end {} {}", index, EnumUtils<ControlJobState>::ToString(outcome)));
                    slot.Kind().End(outcome);
                } else if (choice < 61) {
                    slot.Kind().endsInCancel = !slot.Kind().endsInCancel;
                    Note(Format("endsInCancel {} {}", index, slot.Kind().endsInCancel));
                } else if (choice < 66) {
                    Note(Format("print {}", index));
                    slot.Kind().Print();
                } else if (choice < 76) {
                    Note("poll");
                    _jobs.Poll();
                    polled = true;
                } else {
                    Cancel();
                }
                Check(polled);
            }

            void StartAndAdopt(size_t index) {
                Slot& slot = _slots[index];
                const Optional<uint64_t> before = _jobs.GetOperation(kKindNames[index]);
                // A panel refuses to start while it runs; one that took nothing gives no job
                const bool starts = !slot.Kind().IsRunning();
                if (starts) {
                    slot.Kind().Start();
                }
                Note(Format("adopt {}{}", index, starts ? "" : " (refused)"));
                const Optional<String> id = _jobs.Adopt(kKindNames[index], {}, before.value_or(0));
                if (slot.registration == 0 || !starts) {
                    EXPECT_FALSE(id.has_value()) << _trace.c_str();
                    return;
                }
                ASSERT_TRUE(id.has_value()) << _trace.c_str();
                for (const Seen& seen : _seen) {
                    ASSERT_NE(seen.id, *id) << "one job per operation: a new operation, a new id";
                }
                _seen.push_back({*id, index, slot.registration, slot.Kind().GetOperation()});
                EXPECT_EQ(_jobs.Adopt(kKindNames[index], {}, 0), id) << "one job per operation, whoever asks";
            }

            void Cancel() {
                if (_seen.empty() || _random.Chance(1, 10)) {
                    Note("cancel unknown");
                    EXPECT_FALSE(_jobs.Cancel("nothing-0").has_value());
                    return;
                }
                // Mostly a late job: the running ones are among them, and a cancel of a dropped one is the rare case
                const size_t late = std::min<size_t>(_seen.size(), 4);
                const Seen& seen = _random.Chance(3, 4) ? _seen[_seen.size() - 1 - _random.Below(late)] : _random.Pick(_seen);
                const String id = seen.id;
                Note(Format("cancel {}", id));
                const ControlJob* const job = _jobs.Find(id);
                const bool running = job != nullptr && job->IsRunning();
                const bool full = CountFinished() == kMaxFinishedJobs;
                const Slot& slot = _slots[seen.slot];
                const bool replaced = running && slot.registration == seen.registration && slot.kinds[slot.current].GetOperation() != seen.operation;
                const Vector<uint64_t>& heard = slot.kinds[slot.current].cancelledOperations;
                const size_t heardBefore = heard.size();
                const Optional<ControlJobState> state = _jobs.Cancel(id);
                EXPECT_EQ(state.has_value(), job != nullptr);
                // A run that has no job, one the person started, is seen only here
                EXPECT_LE(heard.size(), heardBefore + (replaced ? 0 : 1)) << _trace.c_str();
                if (heard.size() > heardBefore) {
                    EXPECT_EQ(heard.back(), seen.operation) << "the cancel reached another run: " << _trace.c_str();
                }
                if (replaced) {
                    _tally.cancelledAReplacedJob = true;
                }
                _tally.cancelEndedInsideAtAFullList |= running && full && !replaced && state == ControlJobState::Cancelled;
            }

            void Check(bool polled) {
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());

                const Vector<const ControlJob*> listed = _jobs.List();
                size_t finished = 0;
                size_t runningOfSlot[kKinds] = {};
                for (const ControlJob* job : listed) {
                    if (!job->IsRunning()) {
                        ++finished;
                        continue;
                    }
                    EXPECT_EQ(finished, 0u) << "a running job listed behind a finished one";
                    EXPECT_EQ(_jobs.Find(job->GetId()), job);
                }
                EXPECT_LE(finished, kMaxFinishedJobs);
                _tally.fullList |= finished == kMaxFinishedJobs;
                EXPECT_EQ(_jobs.HasRunningJob(), finished != listed.size());

                for (Seen& seen : _seen) {
                    const ControlJob* const job = _jobs.Find(seen.id);
                    if (job == nullptr) {
                        EXPECT_TRUE(seen.dropped || seen.state != ControlJobState::Running) << "a running job was dropped: " << seen.id.c_str();
                        seen.dropped = true;
                        continue;
                    }
                    EXPECT_FALSE(seen.dropped) << "a dropped job came back: " << seen.id.c_str();
                    if (seen.state != ControlJobState::Running) {
                        EXPECT_EQ(job->GetState(), seen.state) << "the state of an ended job moved: " << seen.id.c_str();
                    }
                    seen.state = job->GetState();
                    if (job->IsRunning()) {
                        EXPECT_EQ(seen.registration, _slots[seen.slot].registration) << "a running job of a kind that is gone: " << seen.id.c_str();
                        ++runningOfSlot[seen.slot];
                    }
                }

                for (size_t i = 0; i < kKinds; ++i) {
                    // A job whose operation was replaced runs until the next read of the registry
                    if (polled) {
                        EXPECT_LE(runningOfSlot[i], 1u) << "two running jobs of kind " << i;
                    }
                    for (const SequenceKind& kind : _slots[i].kinds) {
                        Vector<uint64_t> cancelled = kind.cancelledOperations;
                        for (size_t a = 0; a < cancelled.size(); ++a) {
                            for (size_t b = a + 1; b < cancelled.size(); ++b) {
                                EXPECT_NE(cancelled[a], cancelled[b]) << "kind " << i << " heard Cancel twice for operation " << cancelled[a];
                            }
                        }
                    }
                }
            }

            uint64_t _seed = 0;
            SeededSequence _random;
            Tally& _tally;
            String _trace;
            // Before the registry: the handles in them outlive it
            Slot _slots[kKinds];
            ControlJobs _jobs;
            uint64_t _registrations = 0;
            Vector<Seen> _seen;
        };

    }  // namespace

    TEST(ControlJobsSequenceTest, TheRegistryHoldsItsInvariantsOverRandomOperations) {
        Tally tally;
        for (const uint64_t seed : kSeeds) {
            SCOPED_TRACE(Format("seed {}", seed).c_str());
            SequenceRun(seed, tally).Steps();
        }

        EXPECT_TRUE(tally.fullList);
        EXPECT_TRUE(tally.cancelEndedInsideAtAFullList);
        EXPECT_TRUE(tally.cancelledAReplacedJob);
    }

}  // namespace BECore::Tests
