// The out list of a method called by name (Reflection/TypeInfo.h, MethodDesc): the last non-const list reference of a void method is its result.

#include "MethodOutListTest.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <Generated/MethodOutListTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::MethodOutListData {

    namespace {

        /// The JSON text of what @p method wrote, or the message of its refusal
        String CallText(OlTool& tool, StringView method, StringView argumentsJson) {
            JsonDeserializer reader;
            EXPECT_TRUE(reader.Load(argumentsJson));
            String text;
            JsonWriter writer(text);
            JsonStreamSerializer serializer(writer);
            const auto outcome = CallMethod(TypedRef::Of(tool), method, reader, serializer);
            serializer.Finish();
            return outcome.has_value() ? text : outcome.error().message;
        }

    }  // namespace

    void OlTool::Points(int32_t count, int32_t depth, Vector<OlPoint>& out) {
        ++calls;
        seen = {out.size(), out.capacity()};
        for (int32_t i = 0; i < count; ++i) {
            OlPoint point;
            point.x = i;
            point.y = depth;
            out.push_back(point);
            if (i == 0 && depth > 0) {
                inner = CallText(*this, "Points", "{{\"count\":2,\"depth\":{}}}"_format(depth - 1));
            }
        }
    }

}  // namespace BECore::MethodOutListData

namespace BECore::Tests {

    using namespace MethodOutListData;

    namespace {

        const MethodDesc& Method(StringView name) {
            const TypeInfo& info = Require(TypeRegistry::GetInstance().Find("OlTool"));
            for (const MethodDesc& method : info.methods) {
                if (method.name == name) {
                    return method;
                }
            }
            ADD_FAILURE() << "no method " << String(name).c_str();
            return At(info.methods, 0);
        }

    }  // namespace

    TEST(MethodOutListTest, TheOutListIsNoParameterAndIsTheResult) {
        const MethodDesc& points = Method("Points");
        ASSERT_TRUE(points.callable);
        EXPECT_EQ(points.invokeValues, nullptr);
        ASSERT_EQ(points.params.size(), 2U);
        EXPECT_EQ(At(points.params, 1).name, "depth");
        ASSERT_EQ(points.result->kind, TypeKind::List);
        EXPECT_EQ(points.result->element->ObjectName(), "OlPoint");

        OlTool tool;
        EXPECT_EQ(CallText(tool, "Points", R"({"count":2,"depth":0})"), R"({"result":[{"x":0,"y":0},{"x":1,"y":0}]})");
        EXPECT_EQ(CallText(tool, "Points", R"({"count":0,"depth":0})"), R"({"result":[]})");
    }

    TEST(MethodOutListTest, AListKeepsItsBufferAndNothingOfTheCallBefore) {
        OlTool tool;
        CallText(tool, "Points", R"({"count":8,"depth":0})");
        CallText(tool, "Points", R"({"count":2,"depth":0})");
        EXPECT_EQ(tool.seen.size, 0U);
        EXPECT_GE(tool.seen.capacity, 8U) << "the out list is the one of the call before";

        CallText(tool, "Count", R"({"values":[1,2,3,4,5,6,7,8]})");
        EXPECT_EQ(CallText(tool, "Count", R"({"values":[9]})"), R"({"result":1})");
        EXPECT_GE(tool.seen.capacity, 8U) << "the list argument is the one of the call before";
    }

    TEST(MethodOutListTest, ACallMadeByTheMethodItselfTakesAListOfItsOwn) {
        OlTool tool;
        const String outer = CallText(tool, "Points", R"({"count":3,"depth":1})");

        EXPECT_EQ(tool.inner, R"({"result":[{"x":0,"y":0},{"x":1,"y":0}]})");
        EXPECT_EQ(outer, R"({"result":[{"x":0,"y":1},{"x":1,"y":1},{"x":2,"y":1}]})");
        EXPECT_EQ(tool.calls, 2);
    }

    TEST(MethodOutListTest, AnotherNonConstReferenceIsNotCallable) {
        for (const StringView name : {"Change", "NotLast", "AlsoReturns"}) {
            EXPECT_FALSE(Method(name).callable) << String(name).c_str();
            EXPECT_EQ(Method(name).invoke, nullptr) << String(name).c_str();
        }
        EXPECT_EQ(Method("NotLast").params.size(), 2U) << "a method that cannot be called lists every parameter";
    }

    TEST(MethodOutListTest, ARefusedCallDoesNotRunTheMethodAndTheOutListIsNoArgument) {
        OlTool tool;
        EXPECT_TRUE(Contains(CallText(tool, "Points", R"({"count":"two","depth":0})"), "count"));
        EXPECT_TRUE(Contains(CallText(tool, "Points", R"({"count":1,"depth":0,"out":[]})"), "out"));
        EXPECT_EQ(tool.calls, 0);
    }

}  // namespace BECore::Tests
