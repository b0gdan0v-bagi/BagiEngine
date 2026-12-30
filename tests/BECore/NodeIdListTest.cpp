// A list of NodeId as a parameter and a result of a method, through the script host and `call_method`

#include "NodeIdListTest.h"

#include <Apps/AppControl.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/ControlTestSupport.h>
#include <Generated/NodeIdListTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace NodeIdListData;

    namespace {

        /// One list table of node ids, or the struct that holds it
        class NodeIdTables final : public IScriptValues {
        public:
            static constexpr ScriptTable kList{0};
            static constexpr ScriptTable kBag{1};

            std::expected<ScriptValue, ScriptError> Field(ScriptTable /*table*/, StringView name, Optional<MathType> /*math*/) override {
                if (name == "ids") {
                    return ScriptValue(kList);
                }
                return name == "one" ? ScriptValue(NodeId{9}) : ScriptValue{};
            }

            std::expected<size_t, ScriptError> Size(ScriptTable /*table*/) override {
                return items.size();
            }

            std::expected<ScriptValue, ScriptError> Element(ScriptTable /*table*/, size_t index, Optional<MathType> /*math*/) override {
                return ScriptValue(items[index]);
            }

            std::expected<void, ScriptError> Keys(ScriptTable /*table*/, FunctionRef<bool(StringView)> visitor) override {
                if (visitor("ids")) {
                    static_cast<void>(visitor("one"));
                }
                return {};
            }

            size_t Mark() override {
                return 0;
            }

            void Release(size_t /*mark*/) override {}

            Vector<NodeId> items{NodeId{3}, NodeId{5}};
        };

        String ScriptCallResult(NodeIdTool& tool, StringView method, ScriptTable argument) {
            ControlRoots roots;
            ScriptHost host{roots};
            const auto handle = host.Attach(TypedRef::Of(tool), false);
            if (!handle) {
                return "not attached";
            }

            NodeIdTables tables;
            String written;
            JsonWriter json(written);
            JsonStreamSerializer sink(json);
            const Array<ScriptValue, 1> arguments{ScriptValue(argument)};
            const auto result = host.Call(*handle, method, Span<const ScriptValue>(arguments.data(), arguments.size()), &tables, &sink);
            sink.Finish();
            return result ? written : String(result.error().message);
        }

    }  // namespace

    TEST(NodeIdListTest, AScriptPassesAndReceivesAListOfNodeIds) {
        NodeIdTool tool;

        const String reversed = ScriptCallResult(tool, "Reverse", NodeIdTables::kList);
        EXPECT_EQ(tool.taken, (Vector<NodeId>{NodeId{3}, NodeId{5}}));
        EXPECT_NE(reversed.find("\"result\":[5,3]"), String::npos) << reversed.c_str();

        tool.taken.clear();
        const String bag = ScriptCallResult(tool, "Pass", NodeIdTables::kBag);
        EXPECT_EQ(tool.taken, (Vector<NodeId>{NodeId{3}, NodeId{5}}));
        EXPECT_NE(bag.find("\"ids\":[3,5]"), String::npos) << bag.c_str();
        EXPECT_NE(bag.find("\"one\":9"), String::npos) << bag.c_str();
    }

    TEST(NodeIdListTest, CallMethodPassesAndReceivesAListOfNodeIds) {
        NodeIdTool tool;
        ControlService service;
        RegisterControlBuiltins(service);
        service.Roots().Register("ids", ControlRoot{[&tool] { return TypedRef::Of(tool); }});

        const ControlReply reversed = CallControlText(service, 1, "call_method", R"({"root":"ids","method":"Reverse","arguments":{"ids":[3,5]}})");
        ASSERT_TRUE(reversed.IsOk()) << reversed.ErrorMessage().c_str();
        EXPECT_EQ(tool.taken, (Vector<NodeId>{NodeId{3}, NodeId{5}}));
        EXPECT_EQ(RawOf(reversed.Result(), "result"), "[5,3]");

        const ControlReply bag = CallControlText(service, 2, "call_method", R"({"root":"ids","method":"Pass","arguments":{"bag":{"ids":[7],"one":9}}})");
        ASSERT_TRUE(bag.IsOk()) << bag.ErrorMessage().c_str();
        EXPECT_EQ(tool.taken, (Vector<NodeId>{NodeId{7}}));
        EXPECT_EQ(RawOf(bag.Result(), "result"), R"({"ids":[7],"one":9})");
    }

}  // namespace BECore::Tests
