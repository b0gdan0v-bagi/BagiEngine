// Named formulas (Values/Formulas) as a compile reads them: the same values as the text written out, a value read more than once computed once, and what is refused.

#include <BECore/ProgramListTypes.h>
#include <BECore/ValueTestTypes.h>
#include <BECore/Values/Explain/ProgramTrace.h>
#include <BECore/Values/Formulas/NamedFormulas.h>
#include <BECore/Values/Programs/ExprChecker.h>
#include <BECore/Values/Programs/Interpreter.h>
#include <BECore/Values/Programs/ProgramCompiler.h>
#include <BECore/Values/Value.h>
#include <Common/Printers.h>
#include <Common/TestText.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ValueTestData;
    using namespace ProgramListData;

    namespace {

        using Declared = std::initializer_list<Pair<StringView, StringView>>;

        NamedFormulas Formulas(Declared declared) {
            NamedFormulas formulas;
            for (const auto& [name, expr] : declared) {
                const auto added = formulas.Add(name, expr);
                EXPECT_TRUE(added.has_value()) << (added.has_value() ? "" : added.error().c_str());
            }
            return formulas;
        }

        CompileOptions Reading(const NamedFormulas& formulas, bool fuse = true) {
            CompileOptions options;
            options.formulas = &formulas;
            options.fuse = fuse;
            return options;
        }

        template <typename T>
        Value<T> Compiled(StringView text, const ContextDecl& declaration, const CompileOptions& options = {}) {
            const auto compiled = CompileValue<T>(text, declaration, options);
            EXPECT_TRUE(compiled.has_value()) << String(text).c_str() << ": " << (compiled.has_value() ? "" : compiled.error().message.c_str());
            return compiled.has_value() ? *compiled : Value<T>();
        }

        /// The error of a text that must not compile; a refused text must leave the pool as it was
        ProgramError Refused(StringView text, const TypeDesc& expected, const ContextDecl& declaration, const CompileOptions& options) {
            const size_t pooled = ProgramPool::Count();
            const auto compiled = CompileExpression(text, declaration, expected, options);
            EXPECT_FALSE(compiled.has_value()) << String(text).c_str();
            EXPECT_EQ(ProgramPool::Count(), pooled) << String(text).c_str();
            return compiled.has_value() ? ProgramError{} : compiled.error();
        }

        template <typename T>
        size_t CountOf(const Value<T>& value, Opcode opcode) {
            if (value.Kind() != ValueKind::Program) {
                ADD_FAILURE() << "not a program";
                return 0;
            }
            const Span<const Instruction> code = ProgramPool::Get(value.Id()).Code();
            return static_cast<size_t>(std::count_if(code.begin(), code.end(), [opcode](const Instruction& ins) { return ins.op == opcode; }));
        }

        struct State {
            bool alive;
            int32_t attack;
            int64_t score;
            float speed;
            double precise;
            int32_t level;
            float power;
            Vec3 velocity;
            ValueElement element;
        };

        const State kStates[] = {
            {true, 12, 40000000000, 1.5f, 0.25, 3, 2.5f, {1.0f, 2.0f, 3.0f}, ValueElement::Water},
            {false, 0, 0, -0.0f, -0.0, 0, 0.0f, {-0.0f, 0.0f, -0.0f}, ValueElement::Fire},
            {true, -7, -5, std::numeric_limits<float>::quiet_NaN(), 1e9, 5, -4.0f, {std::numeric_limits<float>::quiet_NaN(), -2.0f, 0.5f}, ValueElement::Earth},
            {true, 1000, 7, 0.1f, 0.1, 20, std::numeric_limits<float>::infinity(), {0.1f, 0.2f, 0.3f}, ValueElement::Fire},
        };

        void Apply(ValueWorld& world, const State& state) {
            world.caster.alive = state.alive;
            world.caster.attack = state.attack;
            world.caster.score = state.score;
            world.caster.speed = state.speed;
            world.caster.precise = state.precise;
            world.caster.velocity = state.velocity;
            world.caster.element = state.element;
            world.cast.level = state.level;
            world.cast.power = state.power;
        }

        /// @p named reads names of @p formulas and @p written is the same formula with the texts in their place: the same bits over every state, fused and unfused
        template <typename T>
        void ExpectSameBits(const NamedFormulas& formulas, StringView named, StringView written) {
            for (const bool fuse : {true, false}) {
                ValueWorld world;
                const Value<T> byName = Compiled<T>(named, world.declaration, Reading(formulas, fuse));
                CompileOptions plain;
                plain.fuse = fuse;
                const Value<T> byText = Compiled<T>(written, world.declaration, plain);
                for (const State& state : kStates) {
                    Apply(world, state);
                    const T expected = byText.Evaluate(world.context);
                    const T actual = byName.Evaluate(world.context);
                    EXPECT_EQ(std::memcmp(&actual, &expected, sizeof(T)), 0) << String(named).c_str() << (fuse ? " fused" : " unfused") << " with attack " << state.attack;
                }
            }
        }

        struct HandWorld {
            ContextDecl declaration;
            ProgramListHand hand;
            Context context;

            HandWorld() {
                static_cast<void>(declaration.Add<ProgramListHand>("hand"));
                context = Context(declaration);
                context.Set(0, hand);
                hand.before = 3;
                int32_t rank = 0;
                for (ProgramListTile& tile : hand.tiles) {
                    tile.rank = ++rank;
                }
                hand.sets.resize(2);
            }

            HandWorld(const HandWorld&) = delete;
            HandWorld& operator=(const HandWorld&) = delete;
        };

        /// The places of the instructions of @p opcode in the code of @p value
        template <typename T>
        Vector<size_t> PlacesOf(const Value<T>& value, Opcode opcode) {
            Vector<size_t> places;
            if (value.Kind() != ValueKind::Program) {
                ADD_FAILURE() << "not a program";
                return places;
            }
            const Span<const Instruction> code = ProgramPool::Get(value.Id()).Code();
            for (size_t i = 0; i < code.size(); ++i) {
                if (code[i].op == opcode) {
                    places.push_back(i);
                }
            }
            return places;
        }

        /// The sum of @p names, each read twice, as a tree low enough for the parser
        String SumOfPairs(Span<const String> names) {
            if (names.size() == 1) {
                return Format("({} + {})", names[0], names[0]);
            }
            const size_t half = names.size() / 2;
            return Format("({} + {})", SumOfPairs(names.subspan(0, half)), SumOfPairs(names.subspan(half)));
        }

    }  // namespace

    TEST(NamedFormulaCompileTest, ASetTakesOnlyOnePlainNameOnce) {
        NamedFormulas formulas;
        ASSERT_TRUE(formulas.Add("_total2", "1").has_value());
        for (const StringView name : {"", "a.b", "a b", " a", "2a", "a-b", "true", "false", "'a'", "a()", "_total2"}) {
            EXPECT_FALSE(formulas.Add(name, "1").has_value()) << String(name).c_str();
        }
        EXPECT_EQ(formulas.Entries().size(), 1U);
        for (size_t i = formulas.Entries().size(); i < kMaxNamedFormulas; ++i) {
            ASSERT_TRUE(formulas.Add(Format("f{}", i), "1").has_value());
        }
        EXPECT_FALSE(formulas.Add("one_more", "1").has_value());
        EXPECT_EQ(formulas.Entries().size(), kMaxNamedFormulas);
        EXPECT_EQ(formulas.Find("one_more"), nullptr);
    }

    TEST(NamedFormulaCompileTest, AValueUsedTwiceGivesTheBitsOfTheRepeatedText) {
        ExpectSameBits<int32_t>(Formulas({{"h", "caster.attack % 7 + cast.level"}}), "clamp(h, 0, h * 2) + h",
                                "clamp(caster.attack % 7 + cast.level, 0, (caster.attack % 7 + cast.level) * 2) + (caster.attack % 7 + cast.level)");
        ExpectSameBits<int64_t>(Formulas({{"s", "caster.score + int64(cast.level)"}}), "s * s - s",
                                "(caster.score + int64(cast.level)) * (caster.score + int64(cast.level)) - (caster.score + int64(cast.level))");
        ExpectSameBits<float>(Formulas({{"v", "caster.speed * cast.power + 1"}}), "min(v, v * 0) + v",
                              "min(caster.speed * cast.power + 1, (caster.speed * cast.power + 1) * 0) + (caster.speed * cast.power + 1)");
        // A shared value that the peephole pass writes as one instruction
        ExpectSameBits<float>(Formulas({{"v", "caster.speed * 3 + 0.5"}}), "v * v", "(caster.speed * 3 + 0.5) * (caster.speed * 3 + 0.5)");
        ExpectSameBits<double>(Formulas({{"d", "caster.precise * 3"}}), "d + sqrt(d)", "caster.precise * 3 + sqrt(caster.precise * 3)");
        ExpectSameBits<Vec3>(Formulas({{"p", "caster.velocity * cast.power"}}), "p + p * 2", "caster.velocity * cast.power + (caster.velocity * cast.power) * 2");
        ExpectSameBits<float>(Formulas({{"p", "caster.velocity * cast.power"}}), "p.x * p.y + p.z",
                              "(caster.velocity * cast.power).x * (caster.velocity * cast.power).y + (caster.velocity * cast.power).z");
        ExpectSameBits<ValueElement>(Formulas({{"e", "select(cast.level > 2, caster.element, Fire)"}}), "select(e == Fire, Water, e)",
                                     "select(select(cast.level > 2, caster.element, Fire) == Fire, Water, select(cast.level > 2, caster.element, Fire))");
        ExpectSameBits<bool>(Formulas({{"b", "caster.alive && cast.level > 2"}}), "b != (cast.power > 0) || !b",
                             "(caster.alive && cast.level > 2) != (cast.power > 0) || !(caster.alive && cast.level > 2)");
    }

    TEST(NamedFormulaCompileTest, AValueReadTwiceIsComputedOnce) {
        const ValueWorld world;
        const NamedFormulas formulas = Formulas({{"v", "caster.attack * cast.level"}});
        const auto value = Compiled<int32_t>("v + v - v", world.declaration, Reading(formulas, false));
        EXPECT_EQ(CountOf(value, Opcode::MulInt32), 1U);
        EXPECT_EQ(CountOf(value, Opcode::LoadSlotInt32), 2U);
    }

    TEST(NamedFormulaCompileTest, AValueReadOnceIsTheProgramOfTheWrittenText) {
        const ValueWorld world;
        const NamedFormulas formulas = Formulas({{"base", "caster.attack + cast.level"}, {"scaled", "base * 3 - 1"}});
        const auto byName = Compiled<int32_t>("abs(scaled) % 100", world.declaration, Reading(formulas));
        const size_t pooled = ProgramPool::Count();
        const auto byText = Compiled<int32_t>("abs((caster.attack + cast.level) * 3 - 1) % 100", world.declaration);
        ASSERT_EQ(byName.Kind(), ValueKind::Program);
        EXPECT_EQ(byName.Id(), byText.Id());
        EXPECT_EQ(ProgramPool::Count(), pooled);
        // A text that reads no name does not change with the names around it
        EXPECT_EQ(Compiled<int32_t>("abs((caster.attack + cast.level) * 3 - 1) % 100", world.declaration, Reading(formulas)).Id(), byText.Id());
    }

    TEST(NamedFormulaCompileTest, AValueReadInALoopIsComputedBeforeIt) {
        const HandWorld world;
        const NamedFormulas formulas = Formulas({{"bonus", "hand.before * 10"}, {"total", "sum(hand.tiles, t, t.rank + bonus)"}});
        const int32_t ranks = 14 * 15 / 2;
        const int32_t total = ranks + 14 * 30;
        for (const StringView text : {"sum(hand.tiles, t, t.rank + bonus)", "total"}) {
            const auto value = Compiled<int32_t>(text, world.declaration, Reading(formulas, false));
            const Vector<size_t> multiplications = PlacesOf(value, Opcode::MulInt32);
            const Vector<size_t> loops = PlacesOf(value, Opcode::LoopBegin);
            ASSERT_EQ(multiplications.size(), 1U) << String(text).c_str();
            ASSERT_EQ(loops.size(), 1U) << String(text).c_str();
            EXPECT_LT(multiplications[0], loops[0]) << String(text).c_str();
            EXPECT_EQ(value.Evaluate(world.context), total) << String(text).c_str();
        }
        // A formula with a loop of its own, read in a loop, runs once and not per element
        const auto nested = Compiled<int32_t>("sum(hand.sets, s, total)", world.declaration, Reading(formulas, false));
        const Vector<size_t> begins = PlacesOf(nested, Opcode::LoopBegin);
        const Vector<size_t> ends = PlacesOf(nested, Opcode::LoopEnd);
        ASSERT_EQ(begins.size(), 2U);
        ASSERT_EQ(ends.size(), 2U);
        EXPECT_LT(ends[0], begins[1]);
        EXPECT_EQ(nested.Evaluate(world.context), 2 * total);
    }

    TEST(NamedFormulaCompileTest, AChainAndAnotherNameOfAValueShareIt) {
        ValueWorld world;
        const NamedFormulas formulas = Formulas({{"both", "twice + alias"}, {"alias", "twice"}, {"twice", "caster.attack * 2"}});
        const auto value = Compiled<int32_t>("both + alias", world.declaration, Reading(formulas, false));
        EXPECT_EQ(CountOf(value, Opcode::MulInt32), 1U);
        world.caster.attack = 5;
        EXPECT_EQ(value.Evaluate(world.context), 30);
    }

    TEST(NamedFormulaCompileTest, AChainThatReadsEachNameTwiceCompilesToOneStepPerName) {
        constexpr int kNames = 12;
        NamedFormulas formulas = Formulas({{"d0", "caster.attack"}});
        for (int i = 1; i <= kNames; ++i) {
            ASSERT_TRUE(formulas.Add(Format("d{}", i), Format("d{} + d{}", i - 1, i - 1)).has_value());
        }
        ValueWorld world;
        const auto value = Compiled<int32_t>(Format("d{}", kNames), world.declaration, Reading(formulas, false));
        EXPECT_EQ(CountOf(value, Opcode::AddInt32), static_cast<size_t>(kNames));
        world.caster.attack = 3;
        EXPECT_EQ(value.Evaluate(world.context), 3 << kNames);
    }

    TEST(NamedFormulaCompileTest, AConstantFoldsAndAFieldIsASlot) {
        ValueWorld world;
        const NamedFormulas formulas = Formulas({{"six", "2 * 3"}, {"attack", "caster.attack"}});
        const auto folded = Compiled<int32_t>("six * six", world.declaration, Reading(formulas));
        ASSERT_TRUE(folded.IsConst());
        EXPECT_EQ(folded.GetConst(), 36);

        const auto entries = Compiled<int32_t>("at(cast.level, six, six + 1)", world.declaration, Reading(formulas));
        world.cast.level = 1;
        EXPECT_EQ(entries.Evaluate(world.context), 7);

        const auto field = Compiled<int32_t>("attack", world.declaration, Reading(formulas));
        EXPECT_TRUE(field.IsSlot());
        EXPECT_EQ(field, Compiled<int32_t>("caster.attack", world.declaration));
        world.caster.attack = 21;
        EXPECT_EQ(field.Evaluate(world.context), 21);

        const auto twice = Compiled<int32_t>("attack * attack", world.declaration, Reading(formulas, false));
        EXPECT_EQ(CountOf(twice, Opcode::LoadSlotInt32), 2U);
        EXPECT_EQ(CountOf(twice, Opcode::Copy), 0U);

        const ProgramError refused = Refused("at(0, attack, 1)", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(Contains(refused.message, "constant")) << refused.message.c_str();
        EXPECT_EQ(refused.column, 7U);
    }

    TEST(NamedFormulaCompileTest, ANamedTableIsReadInsideAFormula) {
        ValueTableSet tables;
        tables.Add("Damage", {10.0, 20.0, 30.0});
        const NamedFormulas formulas = Formulas({{"damage", "ByLevel('Damage', cast.level)"}});
        CompileOptions options = Reading(formulas);
        options.tables = &tables;
        ValueWorld world;
        const auto value = Compiled<double>("damage * 2 + damage", world.declaration, options);
        world.cast.level = 1;
        EXPECT_EQ(value.Evaluate(world.context), 60.0);
        EXPECT_TRUE(CheckNamedFormulas(formulas, world.declaration, options).has_value());
        EXPECT_FALSE(CheckNamedFormulas(formulas, world.declaration).has_value());
    }

    TEST(NamedFormulaCompileTest, ANameIsAnOperandWithTheTypeOfItsOwnText) {
        ValueWorld world;
        const NamedFormulas formulas = Formulas({{"one", "1"}, {"Fire", "caster.element"}});
        const ProgramError mixed = Refused("caster.speed + one", DescribeType<float>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(Contains(mixed.message, "operands of one type")) << mixed.message.c_str();
        // A literal beside a name takes the name's type, and a name wins over an enumerator
        const auto same = Compiled<bool>("caster.element == Fire", world.declaration, Reading(formulas));
        world.caster.element = ValueElement::Earth;
        EXPECT_TRUE(same.Evaluate(world.context));
    }

    TEST(NamedFormulaCompileTest, AnUnknownNameIsRefusedWhereItStands) {
        const ValueWorld world;
        const NamedFormulas formulas = Formulas({{"capped", "caster.attack"}, {"bad", "caster.attack + nope"}, {"outer", "bad * 2"}});

        const ProgramError plain = Refused("1 + caped", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_EQ(plain.column, 5U);
        EXPECT_TRUE(Contains(plain.message, "unknown name 'caped'")) << plain.message.c_str();
        EXPECT_TRUE(Contains(plain.message, "'capped'")) << plain.message.c_str();
        EXPECT_TRUE(Contains(plain.message, "the named formulas are: capped, bad, outer")) << plain.message.c_str();

        const ProgramError inside = Refused("1 + bad", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_EQ(inside.column, 5U);
        EXPECT_TRUE(StringView(inside.message).starts_with("named formula 'bad', column 17: unknown name 'nope'")) << inside.message.c_str();

        const ProgramError chained = Refused("1 + outer", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_EQ(chained.column, 5U);
        EXPECT_TRUE(StringView(chained.message).starts_with("named formula 'outer', column 1: named formula 'bad', column 17: unknown name 'nope'")) << chained.message.c_str();
    }

    TEST(NamedFormulaCompileTest, ACycleIsSaidOnce) {
        const ValueWorld world;
        const NamedFormulas formulas = Formulas({{"self", "self + 1"}, {"outer", "1 + a"}, {"a", "b * 2"}, {"b", "a"}});
        const ProgramError self = Refused("2 + self", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_EQ(self.message, "the named formulas make a cycle: self -> self");
        EXPECT_EQ(self.column, 5U);
        const ProgramError pair = Refused("2 + outer", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_EQ(pair.message, "the named formulas make a cycle: a -> b -> a");
        EXPECT_EQ(pair.column, 5U);
    }

    TEST(NamedFormulaCompileTest, ASetIsCheckedWhetherAFormulaIsReadOrNot) {
        const ValueWorld world;
        const NamedFormulas good = Formulas({{"late", "early + 1"}, {"early", "caster.attack"}});
        const size_t pooled = ProgramPool::Count();
        EXPECT_TRUE(CheckNamedFormulas(good, world.declaration).has_value());
        EXPECT_EQ(ProgramPool::Count(), pooled);

        const NamedFormulas broken = Formulas({{"fine", "caster.attack"}, {"unread", "caster.attak"}});
        EXPECT_TRUE(CompileValue<int32_t>("fine + 1", world.declaration, Reading(broken)).has_value());
        const auto unread = CheckNamedFormulas(broken, world.declaration);
        ASSERT_FALSE(unread.has_value());
        EXPECT_EQ(unread.error().column, 0U);
        EXPECT_TRUE(StringView(unread.error().message).starts_with("named formula 'unread', column 1: ")) << unread.error().message.c_str();

        const auto cycle = CheckNamedFormulas(Formulas({{"a", "b"}, {"b", "a"}}), world.declaration);
        ASSERT_FALSE(cycle.has_value());
        EXPECT_EQ(cycle.error().message, "the named formulas make a cycle: a -> b -> a");
        EXPECT_EQ(cycle.error().column, 0U);

        const auto level = CheckNamedFormulas(Formulas({{"cast", "1"}}), world.declaration);
        ASSERT_FALSE(level.has_value());
        EXPECT_TRUE(Contains(level.error().message, "'cast' is a level")) << level.error().message.c_str();
    }

    TEST(NamedFormulaCompileTest, ANameThatMeansSomethingElseIsRefusedWhereItIsRead) {
        const ValueWorld world;
        const NamedFormulas formulas = Formulas({{"caster", "1"}, {"min", "2"}, {"float", "3"}, {"value", "4"}, {"log", "5"}});
        for (const auto& [text, part] : Declared{{"caster.attack + 1", "is a level"}, {"min + 1", "is a function"}, {"float + 1", "is a function"}, {"log + 1", "is a function"}}) {
            const ProgramError error = Refused(text, DescribeType<int32_t>(), world.declaration, Reading(formulas));
            EXPECT_TRUE(Contains(error.message, part)) << error.message.c_str();
            EXPECT_EQ(error.column, 1U);
        }
        // The function stays what it was
        EXPECT_TRUE(CompileValue<int32_t>("min(value, 1)", world.declaration, Reading(formulas)).has_value());
        const ProgramError call = Refused("value(1)", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(Contains(call.message, "'value' is a named formula, not a function")) << call.message.c_str();
    }

    TEST(NamedFormulaCompileTest, ALoopVariableAndANamedFormulaDoNotMix) {
        const HandWorld world;
        const NamedFormulas formulas = Formulas({{"t", "hand.before"}, {"rank", "v.rank"}, {"tiles", "hand.tiles"}});
        const ProgramError variable = Refused("sum(hand.tiles, t, 1)", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(Contains(variable.message, "'t' is a named formula")) << variable.message.c_str();
        // The variable of the reader's loop is not in sight of a formula
        const ProgramError outside = Refused("sum(hand.tiles, v, rank)", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(StringView(outside.message).starts_with("named formula 'rank', column 1: ")) << outside.message.c_str();
        EXPECT_EQ(outside.column, 20U);
        const ProgramError list = Refused("size(tiles)", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(StringView(list.message).starts_with("named formula 'tiles', column 1: 'hand.tiles' is a list")) << list.message.c_str();
    }

    TEST(NamedFormulaCompileTest, AComponentOfAValueIsOneSegment) {
        const ValueWorld world;
        const NamedFormulas formulas = Formulas({{"p", "caster.velocity"}, {"n", "caster.attack"}});
        EXPECT_TRUE(CompileValue<float>("p.y", world.declaration, Reading(formulas)).has_value());
        const ProgramError twice = Refused("p.y.x", DescribeType<float>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(Contains(twice.message, "has no components")) << twice.message.c_str();
        const ProgramError scalar = Refused("n.x", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(Contains(scalar.message, "has no components")) << scalar.message.c_str();
    }

    TEST(NamedFormulaCompileTest, AChainOfNamesGoesNoDeeperThanAFormula) {
        constexpr int kNames = 40;
        NamedFormulas formulas = Formulas({{"c0", "caster.attack"}});
        for (int i = 1; i < kNames; ++i) {
            ASSERT_TRUE(formulas.Add(Format("c{}", i), Format("c{} + 1", i - 1)).has_value());
        }
        const ValueWorld world;
        EXPECT_TRUE(CompileValue<int32_t>("c15", world.declaration, Reading(formulas)).has_value());
        const ProgramError deep = Refused("1 + c39", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(StringView(deep.message).starts_with("the formula and the named formulas it reads go more than")) << deep.message.c_str();
        EXPECT_EQ(deep.column, 5U);
        const auto declared = CheckNamedFormulas(formulas, world.declaration);
        ASSERT_FALSE(declared.has_value());
        EXPECT_EQ(declared.error().message, deep.message);
    }

    TEST(NamedFormulaCompileTest, AFormulaAndWhatItReadsHaveThePartsOfOneText) {
        String table = "at(cast.level";
        for (int i = 0; i < 300; ++i) {
            table += ", 1";
        }
        table += ")";
        const NamedFormulas formulas = Formulas({{"first", table}, {"second", table}});
        const ValueWorld world;
        // A name read twice is typed once, so it counts once
        EXPECT_TRUE(CompileValue<int32_t>("first + first", world.declaration, Reading(formulas)).has_value());
        const ProgramError both = Refused("first + second", DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(Contains(both.message, "more than 512 parts")) << both.message.c_str();
        EXPECT_FALSE(StringView(both.message).starts_with("named formula")) << both.message.c_str();
    }

    TEST(NamedFormulaCompileTest, SharedValuesTakeRegistersUpToTheLimit) {
        NamedFormulas formulas;
        Vector<String> names;
        for (uint32_t i = 0; i <= kMaxProgramRegisters; ++i) {
            names.push_back(Format("r{}", i));
            ASSERT_TRUE(formulas.Add(names.back(), Format("caster.attack + {}", i)).has_value());
        }
        const ValueWorld world;
        const ProgramError full = Refused(SumOfPairs(Span<const String>(names.data(), names.size())), DescribeType<int32_t>(), world.declaration, Reading(formulas));
        EXPECT_TRUE(Contains(full.message, "32 registers")) << full.message.c_str();
        EXPECT_GT(full.column, 0U);
    }

    TEST(NamedFormulaCompileTest, TheTraceOfASharedValueEndsInTheResult) {
        const ValueWorld world;
        const NamedFormulas formulas = Formulas({{"v", "caster.attack * cast.level"}});
        const auto value = Compiled<int32_t>("v + v", world.declaration, Reading(formulas, false));
        ASSERT_EQ(value.Kind(), ValueKind::Program);
        const ProgramTrace trace = ExplainProgram(ProgramPool::Get(value.Id()), world.context, world.declaration);
        ASSERT_NE(trace.root, kNoTraceNode);
        int32_t shown = 0;
        std::memcpy(&shown, trace.nodes[trace.root].image.bytes.data(), sizeof(shown));
        EXPECT_EQ(shown, value.Evaluate(world.context));
        ASSERT_EQ(trace.nodes[trace.root].childCount, 2U);
        const Span<const uint32_t> operands = trace.Children(trace.nodes[trace.root]);
        EXPECT_EQ(operands[0], operands[1]);
    }

}  // namespace BECore::Tests
