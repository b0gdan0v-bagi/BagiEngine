// What a caller with no C++ type at hand does with values it already holds: a reflected method called by `MethodDesc::invokeValues`, an object put
// into a `Context` by its `TypedRef`, a compiled operand evaluated into an image that is then an argument.

#include "MethodValuesTest.h"

#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Effects/EffectProgram.h>
#include <BECore/Values/Programs/ExprChecker.h>
#include <BECore/Values/Programs/ProgramCompiler.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/MethodValuesTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace MethodValuesData;

    namespace {

        const MethodDesc& MethodOf(StringView name) {
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            const TypeInfo& type = Require(registry.Find("MvTarget"));
            return Require(registry.FindMethod(type, name).method);
        }

        template <typename... Values>
        void Call(const MethodDesc& method, MvTarget& target, const Values&... values) {
            const Array<const void*, sizeof...(Values)> arguments{static_cast<const void*>(&values)...};
            method.invokeValues(&target, arguments.data());
        }

        TEST(MethodValuesTest, TheMethodGetsTheValuesTheCallerHolds) {
            MvTarget target;
            // A `"..."_intern` is no `PoolString` object, and the address must be one
            const PoolString name = "mv-name"_intern;

            Call(MethodOf("Numbers"), target, int32_t{-7}, 0.5f, 2.25);
            Call(MethodOf("Switch"), target, true);
            Call(MethodOf("Face"), target, MvSide{MvSide::South});
            Call(MethodOf("Rename"), target, name);
            Call(MethodOf("Peek"), target, int32_t{11});
            Call(MethodOf("Add"), target, int32_t{4});
            Call(MethodOf("Add"), target, int32_t{5});
            MethodOf("Reset").invokeValues(&target, nullptr);

            EXPECT_EQ(target.whole, -7);
            EXPECT_FLOAT_EQ(target.ratio, 0.5f);
            EXPECT_DOUBLE_EQ(target.precise, 2.25);
            EXPECT_TRUE(target.on);
            EXPECT_TRUE(target.side == MvSide::South);
            EXPECT_EQ(target.name, name);
            EXPECT_EQ(target.peeked, 11);
            EXPECT_EQ(target.total, 9);
            EXPECT_EQ(target.resets, 1);
        }

        TEST(MethodValuesTest, AReferenceParameterSeesTheCallersObjectAndAValueParameterACopy) {
            MvTarget target;
            const MvSpot spot;

            Call(MethodOf("Look"), target, spot);
            Call(MethodOf("Shift"), target, spot);

            EXPECT_EQ(target.seenSpot, &spot);
            EXPECT_EQ(target.shifted, 1);
            EXPECT_EQ(spot.x, 0);
        }

        TEST(MethodValuesTest, AVirtualMethodRunsTheOverride) {
            MvLoudTarget loud;

            Call(MethodOf("Report"), loud, int32_t{3});

            EXPECT_EQ(loud.reported, -3);
        }

        TEST(MethodValuesTest, OnlyAMethodThatCanBeFedFromConstValuesHasTheThunk) {
            for (const StringView name : {"TakeOnce", "TakeMany", "Steal"}) {
                EXPECT_NE(MethodOf(name).invoke, nullptr) << String(name).c_str();
                EXPECT_EQ(MethodOf(name).invokeValues, nullptr) << String(name).c_str();
            }
            EXPECT_FALSE(MethodOf("Poke").callable);
            EXPECT_EQ(MethodOf("Poke").invokeValues, nullptr);
        }

        TEST(MethodValuesTest, AnObjectOfADerivedTypePutByItsTypedRefReplacesAWritableLevel) {
            ContextDecl declaration;
            const LevelIndex level = Require(declaration.Add<MvSource>("source"));
            Context context(declaration);
            MvDerivedSource source;
            uint64_t version = 0;
            context.SetMutable(level, static_cast<MvSource&>(source), &version);
            const uint64_t before = context.VersionKey(LevelBit(level));

            context.Set(level, TypedRef::Of(source), &version);

            EXPECT_EQ(context.Object(level), static_cast<const MvSource*>(&source));
            EXPECT_FALSE(context.IsMutable(level));
            EXPECT_NE(context.VersionKey(LevelBit(level)), before);
            context.Set(level, TypedRef{});
            EXPECT_EQ(context.Object(level), nullptr);
        }

        TEST(MethodValuesTest, EvaluatedOperandsAreArgumentsAndNothingAllocates) {
            ContextDecl declaration;
            const LevelIndex level = Require(declaration.Add<MvSource>("source"));
            const ExprType sideType = ExprType::OfEnum(DescribeType<MvSide>());
            const EffectOperand side = EffectOperand::Of(Require(CompileExpression("source.side", declaration, DescribeType<MvSide>())), EffectOperand::FieldBytesOf(sideType));
            const EffectOperand picked = EffectOperand::Of(Require(CompileExpression("select(source.amount > 0, source.side, North)", declaration, DescribeType<MvSide>())));
            const EffectOperand doubled = EffectOperand::Of(Require(CompileExpression("source.amount * 2", declaration, DescribeType<int32_t>())));
            const MethodDesc& face = MethodOf("Face");
            const MethodDesc& numbers = MethodOf("Numbers");
            const MethodDesc& rename = MethodOf("Rename");
            const PoolString name = "mv-held"_intern;
            MvSource source;
            source.side = MvSide::East;
            source.amount = 21;
            const TypedRef reference = TypedRef::Of(source);
            Context context(declaration);
            MvTarget target;
            MvSide fromSlot = MvSide::North;

            ExpectNoAllocations([&] {
                context.Set(level, reference);
                RegisterImage image;
                side.Evaluate(context, image);
                Call(face, target, *reinterpret_cast<const MvSide*>(image.bytes.data()));
                fromSlot = target.side;
                target.side = MvSide::North;
                picked.Evaluate(context, image);
                const Array<const void*, 1> sideArguments{image.bytes.data()};
                face.invokeValues(&target, sideArguments.data());
                doubled.Evaluate(context, image);
                const float ratio = 1.0f;
                const double precise = 2.0;
                const Array<const void*, 3> numberArguments{image.bytes.data(), &ratio, &precise};
                numbers.invokeValues(&target, numberArguments.data());
                Call(rename, target, name);
            });

            EXPECT_TRUE(fromSlot == MvSide::East);
            EXPECT_TRUE(target.side == MvSide::East);
            EXPECT_EQ(target.whole, 42);
            EXPECT_EQ(target.name, name);
        }

    }  // namespace

}  // namespace BECore::Tests
