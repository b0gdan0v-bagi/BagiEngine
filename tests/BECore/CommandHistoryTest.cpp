#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/EditGesture.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// What the commands act on: named numbers, and the order in which they were written
        struct Document {
            HashMap<String, int> values;
            Vector<String> writes;
        };

        /// A number of the document changed; it fails to apply when the document has no number of its name
        class SetValue final : public IEditCommand {
        public:
            SetValue(StringView name, int before, int after) : _name(name), _before(before), _after(after) {}

            [[nodiscard]] bool Apply(Document& document, EditSide side) {
                const auto found = document.values.find(_name);
                if (found == document.values.end()) {
                    return false;
                }
                found->second = side == EditSide::Before ? _before : _after;
                document.writes.push_back("{}={}"_format(_name, found->second));
                return true;
            }

            bool Absorb(IEditCommand& newer) override {
                const auto* other = dynamic_cast<SetValue*>(&newer);
                if (other == nullptr || other->_name != _name) {
                    return false;
                }
                _after = other->_after;
                return true;
            }

            bool HasNoChange() const override {
                return _before == _after;
            }

        private:
            String _name;
            int _before = 0;
            int _after = 0;
        };

        class CommandHistoryTest : public ::testing::Test {
        protected:
            /// Changes numbers of the document and records the change as one step
            Optional<EditStep> Set(StringView label, std::initializer_list<Pair<const char*, int>> changes, StringView mergeTarget = {}) {
                EditStep step{String(label), String(mergeTarget), {}};
                for (const Pair<const char*, int>& change : changes) {
                    int& value = _document.values[change.first];
                    step.commands.push_back(MakeUnique<SetValue>(change.first, value, change.second));
                    value = change.second;
                }
                return _history.Push(eastl::move(step));
            }

            [[nodiscard]] auto Apply() {
                return [this](IEditCommand& command, EditSide side) { return static_cast<SetValue&>(command).Apply(_document, side); };
            }

            EditResult Undo() {
                return _history.Undo(Apply());
            }

            EditResult Redo() {
                return _history.Redo(Apply());
            }

            EditResult JumpTo(size_t position) {
                return _history.JumpTo(position, Apply());
            }

            [[nodiscard]] int Value(const char* name) {
                return _document.values[name];
            }

            [[nodiscard]] String Labels() const {
                String labels;
                for (size_t i = 0; i < _history.GetStepCount(); ++i) {
                    const StringView label = _history.GetLabel(i);
                    labels.append(label.data(), label.size());
                    labels += ';';
                }
                return labels;
            }

            Document _document;
            CommandHistory _history;
        };

    }  // namespace

    TEST_F(CommandHistoryTest, UndoAndRedoGoThroughTheStepsAndTheirCommandsInOrder) {
        Set("one", {{"a", 1}});
        Set("two", {{"a", 2}, {"b", 5}});

        _document.writes.clear();
        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(_document.writes, (Vector<String>{"b=0", "a=1"})) << "the last command of a step is undone first";
        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Value("a"), 0);
        EXPECT_FALSE(_history.CanUndo());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);

        EXPECT_EQ(Redo(), EditResult::Applied);
        _document.writes.clear();
        EXPECT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(_document.writes, (Vector<String>{"a=2", "b=5"}));
        EXPECT_FALSE(_history.CanRedo());
        EXPECT_EQ(Redo(), EditResult::NothingToDo);
    }

    TEST_F(CommandHistoryTest, APushBelowTheTopDropsTheStepsAhead) {
        Set("one", {{"a", 1}});
        Set("two", {{"a", 2}});
        Undo();
        Set("three", {{"a", 3}});

        EXPECT_EQ(Labels(), "one;three;");
        EXPECT_EQ(_history.GetPosition(), 2u);
        EXPECT_FALSE(_history.CanRedo());
        Undo();
        EXPECT_EQ(Value("a"), 1);
    }

    TEST_F(CommandHistoryTest, AStepThatChangesNothingIsNotKeptAndLeavesTheStepsAhead) {
        Set("one", {{"a", 1}});
        Set("two", {{"a", 2}});
        Undo();
        const uint64_t version = _history.Version();
        Set("nothing", {{"a", 1}});

        EXPECT_EQ(Labels(), "one;two;");
        EXPECT_TRUE(_history.CanRedo());
        EXPECT_EQ(_history.Version(), version);
    }

    TEST_F(CommandHistoryTest, StepsOfOneTargetJoinUntilTheStepIsSealed) {
        Set("drag", {{"a", 1}}, "node 1");
        Set("drag further", {{"a", 2}, {"b", 7}}, "node 1");
        Set("drag on", {{"b", 8}}, "node 1");

        ASSERT_EQ(_history.GetStepCount(), 1u);
        EXPECT_EQ(_history.GetLabel(0), "drag on");

        _history.Seal();
        Set("again", {{"a", 3}}, "node 1");
        Set("other", {{"a", 4}}, "node 2");
        Set("plain", {{"a", 5}});
        Set("plain too", {{"a", 6}});
        EXPECT_EQ(Labels(), "drag on;again;other;plain;plain too;");

        JumpTo(1);
        EXPECT_EQ(Value("a"), 2);
        JumpTo(0);
        EXPECT_EQ(Value("a"), 0) << "the joined step goes back to what it started from";
        EXPECT_EQ(Value("b"), 0);
        JumpTo(1);
        EXPECT_EQ(Value("a"), 2);
        EXPECT_EQ(Value("b"), 8);
    }

    TEST_F(CommandHistoryTest, AStepOfAnotherAuthorJoinsNothing) {
        const auto push = [this](StringView author, int value) {
            EditStep step{"edit", "node 1", {}, String(author)};
            step.commands.push_back(MakeUnique<SetValue>("a", _document.values["a"], value));
            _document.values["a"] = value;
            _history.Push(eastl::move(step));
        };

        push("tool", 1);
        push("tool", 2);
        push("editor", 3);

        ASSERT_EQ(_history.GetStepCount(), 2u);
        EXPECT_EQ(_history.GetStep(0).author, "tool");
        EXPECT_EQ(_history.GetStep(1).author, "editor");
    }

    TEST_F(CommandHistoryTest, AKeptStepStaysKeptThroughUndoAndRedoAndTakesNothingMore) {
        Set("drag", {{"a", 1}}, "node 1");
        const uint64_t version = _history.Version();

        _history.MarkKept(0, 1);
        EXPECT_GT(_history.Version(), version);
        const uint64_t kept = _history.Version();
        _history.MarkKept(0, 5);
        EXPECT_EQ(_history.Version(), kept) << "nothing more to keep";

        Set("further", {{"a", 2}}, "node 1");
        ASSERT_EQ(_history.GetStepCount(), 2u);
        EXPECT_FALSE(_history.GetStep(1).kept);
        JumpTo(0);
        JumpTo(2);
        EXPECT_TRUE(_history.GetStep(0).kept);
        EXPECT_FALSE(_history.GetStep(1).kept);
    }

    TEST_F(CommandHistoryTest, TheSerialOfAStepNeverComesBack) {
        Set("one", {{"a", 1}});
        const uint64_t first = _history.GetStep(0).serial;
        Undo();
        Set("in its place", {{"a", 2}});
        const uint64_t second = _history.GetStep(0).serial;
        _history.Clear();
        Set("after the clear", {{"a", 3}});

        EXPECT_NE(second, first);
        EXPECT_NE(_history.GetStep(0).serial, first);
        EXPECT_NE(_history.GetStep(0).serial, second);
    }

    TEST_F(CommandHistoryTest, AnAuthorIsSetOverTheOneAStepHasAndABadIndexChangesNothing) {
        Set("one", {{"a", 1}});
        Set("two", {{"a", 2}});
        const uint64_t version = _history.Version();

        _history.SetStepAuthor(1, "tool");
        EXPECT_EQ(_history.GetStep(1).author, "tool");
        EXPECT_EQ(_history.GetStep(0).author, "");
        EXPECT_GT(_history.Version(), version);

        _history.SetStepAuthor(1, "other");
        EXPECT_EQ(_history.GetStep(1).author, "other");

        const uint64_t named = _history.Version();
        _history.SetStepAuthor(2, "nobody");
        EXPECT_EQ(_history.GetStepCount(), 2u);
        EXPECT_EQ(_history.Version(), named);
        EXPECT_EQ(_history.GetPosition(), 2u);
    }

    TEST_F(CommandHistoryTest, AStepThatWasUndoneAndRedoneTakesNothingMore) {
        Set("drag", {{"a", 1}}, "node 1");
        Undo();
        Redo();
        Set("next drag", {{"a", 2}}, "node 1");

        EXPECT_EQ(Labels(), "drag;next drag;");
    }

    TEST_F(CommandHistoryTest, NothingJoinsTheSavedStep) {
        Set("drag", {{"a", 1}}, "node 1");
        _history.MarkSaved();
        Set("after the save", {{"a", 2}}, "node 1");

        ASSERT_EQ(_history.GetStepCount(), 2u);
        Undo();
        EXPECT_TRUE(_history.IsAtSavedPoint());
        EXPECT_EQ(Value("a"), 1);
    }

    TEST_F(CommandHistoryTest, AJoinedStepThatComesBackToItsStartIsRemoved) {
        Set("one", {{"a", 1}}, "node 1");
        _history.MarkSaved();
        Set("away", {{"a", 2}, {"b", 3}}, "node 1");
        Set("half back", {{"a", 1}}, "node 1");
        ASSERT_EQ(_history.GetStepCount(), 2u) << "b still differs";
        Set("back", {{"b", 0}}, "node 1");

        EXPECT_EQ(Labels(), "one;");
        EXPECT_TRUE(_history.IsAtSavedPoint());
        Set("new", {{"a", 4}}, "node 1");
        EXPECT_EQ(Labels(), "one;new;") << "the step below the removed one takes nothing";
    }

    TEST_F(CommandHistoryTest, APushAnswersTheStepThatWasNotKept) {
        EXPECT_FALSE(Set("kept", {{"a", 1}}, "node 1").has_value());
        EXPECT_FALSE(Set("joined", {{"b", 2}}, "node 1").has_value());

        const Optional<EditStep> refused = Set("nothing", {{"a", 1}});
        ASSERT_TRUE(refused.has_value());
        EXPECT_EQ(refused->label, "nothing");

        EXPECT_FALSE(Set("half back", {{"b", 0}}, "node 1").has_value());
        const Optional<EditStep> dropped = Set("back", {{"a", 0}}, "node 1");
        ASSERT_TRUE(dropped.has_value());
        EXPECT_EQ(dropped->commands.size(), 2u) << "the joined step with all it held, not the edit that brought it back";
    }

    TEST_F(CommandHistoryTest, TheOldestStepGoesPastTheCapAndTheSavedPointMovesWithTheRest) {
        for (size_t i = 0; i < CommandHistory::kMaxSteps; ++i) {
            Set("fill", {{"a", static_cast<int>(i) + 1}});
        }
        JumpTo(1);
        _history.MarkSaved();
        JumpTo(CommandHistory::kMaxSteps);
        Set("over", {{"a", -1}});

        EXPECT_EQ(_history.GetStepCount(), CommandHistory::kMaxSteps);
        EXPECT_EQ(_history.GetPosition(), CommandHistory::kMaxSteps);
        JumpTo(0);
        EXPECT_EQ(Value("a"), 1) << "the first step can no longer be undone";
        EXPECT_TRUE(_history.IsAtSavedPoint()) << "the state saved after it is position 0 now";

        JumpTo(CommandHistory::kMaxSteps);
        Set("over again", {{"a", -2}});
        JumpTo(0);
        EXPECT_FALSE(_history.IsAtSavedPoint()) << "no position leads to the saved state";
    }

    TEST_F(CommandHistoryTest, ACommandThatCannotApplyDropsItsStepAndTheOthersStillRun) {
        Set("one", {{"a", 1}});
        Set("two", {{"a", 2}, {"gone", 3}, {"b", 4}});
        Set("three", {{"a", 5}});
        _history.MarkSaved();
        Undo();
        _document.values.erase("gone");

        EXPECT_EQ(Undo(), EditResult::StepDropped);
        EXPECT_EQ(Value("a"), 1);
        EXPECT_EQ(Value("b"), 0);
        EXPECT_EQ(Labels(), "one;three;");
        EXPECT_EQ(_history.GetPosition(), 1u);
        Redo();
        EXPECT_FALSE(_history.IsAtSavedPoint()) << "no position stands for the saved document";
    }

    TEST_F(CommandHistoryTest, AJumpPassesOverADroppedStepAndEndsAtTheWantedState) {
        Set("one", {{"a", 1}});
        Set("two", {{"gone", 2}});
        Set("three", {{"b", 3}});
        Set("four", {{"b", 4}});
        EXPECT_EQ(JumpTo(0), EditResult::Applied);
        EXPECT_EQ(Value("a"), 0);
        _document.values.erase("gone");

        EXPECT_EQ(JumpTo(3), EditResult::StepDropped);
        EXPECT_EQ(Labels(), "one;three;four;");
        EXPECT_EQ(_history.GetPosition(), 2u) << "the state after \"three\"";
        EXPECT_EQ(Value("b"), 3);
        EXPECT_EQ(JumpTo(_history.GetStepCount() + 1), EditResult::NothingToDo);
        EXPECT_EQ(Value("b"), 3);
    }

    TEST_F(CommandHistoryTest, TheSavedPointIsFoundAgainByUndoAndRedoUntilItsStepIsDropped) {
        EXPECT_TRUE(_history.IsAtSavedPoint()) << "a new history is saved";
        Set("one", {{"a", 1}});
        EXPECT_FALSE(_history.IsAtSavedPoint());
        Set("two", {{"a", 2}});
        _history.MarkSaved();
        Undo();
        EXPECT_FALSE(_history.IsAtSavedPoint());
        Redo();
        EXPECT_TRUE(_history.IsAtSavedPoint());
        Undo();
        Set("instead", {{"a", 3}});
        Undo();
        Undo();
        Redo();
        Redo();
        EXPECT_FALSE(_history.IsAtSavedPoint());

        _history.MarkSaved();
        _history.ForgetSavedPoint();
        EXPECT_FALSE(_history.IsAtSavedPoint());

        _history.Clear();
        EXPECT_TRUE(_history.IsAtSavedPoint());
        EXPECT_EQ(_history.GetStepCount(), 0u);
    }

    TEST_F(CommandHistoryTest, TheVersionMovesWithWhatAViewShowsAndNotWithASeal) {
        uint64_t last = _history.Version();
        const auto moved = [&] {
            const uint64_t now = _history.Version();
            return eastl::exchange(last, now) != now;
        };

        Set("one", {{"a", 1}}, "node 1");
        EXPECT_TRUE(moved()) << "push";
        Set("joined", {{"a", 2}}, "node 1");
        EXPECT_TRUE(moved()) << "merge";
        Undo();
        EXPECT_TRUE(moved()) << "undo";
        Redo();
        EXPECT_TRUE(moved()) << "redo";
        _history.MarkSaved();
        EXPECT_TRUE(moved()) << "saved";
        _history.ForgetSavedPoint();
        EXPECT_TRUE(moved()) << "saved point forgotten";
        _history.Clear();
        EXPECT_TRUE(moved()) << "clear";

        _history.Seal();
        _history.MarkSaved();
        _history.Clear();
        JumpTo(0);
        EXPECT_FALSE(moved()) << "an editor calls these every frame";
    }

    TEST(EditGestureTest, AGestureEndsWhenNoItemIsActiveOrAnotherOneIs) {
        EditGesture gesture;
        EXPECT_TRUE(gesture.Ended(0));
        EXPECT_FALSE(gesture.Ended(7)) << "what was recorded since the last call is of the item taken up";
        EXPECT_FALSE(gesture.Ended(7));
        EXPECT_TRUE(gesture.Ended(8));
        EXPECT_FALSE(gesture.Ended(8));
        EXPECT_TRUE(gesture.Ended(0));
        EXPECT_TRUE(gesture.Ended(0));
    }

}  // namespace BECore::Tests
