// Structs, lists, nodes and components as arguments and results of a script call (BECore/Scripting/ScriptHost.h), over a C++ stand-in for the
// tables and the links of a binding; no refusal may run the method.

#include "ScriptCallTablesTest.h"

#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scripting/ScriptArgumentReader.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/AllocCheck.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/ScriptCallTablesTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ScriptTableData;

    namespace {

        ScriptValue Int(int64_t value) {
            return ScriptValue(std::in_place_type<int64_t>, value);
        }

        ScriptValue Number(double value) {
            return ScriptValue(std::in_place_type<double>, value);
        }

        ScriptValue Text(StringView value) {
            return ScriptValue(std::in_place_type<StringView>, value);
        }

        /// The value a call gave, or a default-made one with a failure of the case
        template <typename T>
        T Held(const std::expected<ScriptValue, ScriptError>& result) {
            if (!result.has_value()) {
                ADD_FAILURE() << result.error().message.c_str();
                return T{};
            }
            const T* held = std::get_if<T>(&*result);
            if (held == nullptr) {
                ADD_FAILURE() << "the value is of another type, alternative " << result->index();
                return T{};
            }
            return *held;
        }

        /// The tables of a binding. It counts what it holds as a VM with a value stack would
        class FakeTables final : public IScriptValues {
        public:
            using Field_ = Pair<StringView, ScriptValue>;

            ScriptTable Struct(std::initializer_list<Field_> fields) {
                _tables.push_back({Vector<Field_>(fields.begin(), fields.end()), {}});
                return ScriptTable{static_cast<uint32_t>(_tables.size() - 1)};
            }

            ScriptTable List(std::initializer_list<ScriptValue> items) {
                _tables.push_back({{}, Vector<ScriptValue>(items.begin(), items.end())});
                return ScriptTable{static_cast<uint32_t>(_tables.size() - 1)};
            }

            Vector<ScriptValue>& Items(ScriptTable table) {
                return _tables[table.id].items;
            }

            Vector<Field_>& Fields(ScriptTable table) {
                return _tables[table.id].fields;
            }

            std::expected<ScriptValue, ScriptError> Field(ScriptTable table, StringView name, Optional<MathType> /*math*/) override {
                for (const auto& [key, value] : _tables[table.id].fields) {
                    if (key == name) {
                        return Give(value);
                    }
                }
                return ScriptValue{};
            }

            std::expected<size_t, ScriptError> Size(ScriptTable table) override {
                if (!_tables[table.id].fields.empty()) {
                    return std::unexpected(ScriptError{ScriptStatus::type_mismatch, String("the table is no list")});
                }
                return _tables[table.id].items.size();
            }

            std::expected<ScriptValue, ScriptError> Element(ScriptTable table, size_t index, Optional<MathType> /*math*/) override {
                return Give(_tables[table.id].items[index]);
            }

            std::expected<void, ScriptError> Keys(ScriptTable table, FunctionRef<bool(StringView)> visitor) override {
                if (!_tables[table.id].items.empty()) {
                    return std::unexpected(ScriptError{ScriptStatus::type_mismatch, String("a key is no name")});
                }
                for (const auto& field : _tables[table.id].fields) {
                    if (!visitor(field.first)) {
                        break;
                    }
                }
                return {};
            }

            size_t Mark() override {
                return _held;
            }

            void Release(size_t mark) override {
                EXPECT_LE(mark, _held);
                _held = mark;
            }

            [[nodiscard]] size_t Held() const {
                return _held;
            }

            [[nodiscard]] size_t Peak() const {
                return _peak;
            }

        private:
            struct Table {
                Vector<Field_> fields;
                Vector<ScriptValue> items;
            };

            ScriptValue Give(const ScriptValue& value) {
                _peak = std::max(_peak, ++_held);
                return value;
            }

            Vector<Table> _tables;
            size_t _held = 0;
            size_t _peak = 0;
        };

        /// The nodes a script of the test may reach, and component handles attached to the host
        class FakeLinks final : public IScriptLinks {
        public:
            explicit FakeLinks(ScriptHost& host) : _host(host) {}

            void Add(const IntrusivePtr<SceneNode>& node) {
                _nodes.push_back(node);
            }

            void Remove(const SceneNode& node) {
                for (IntrusivePtr<SceneNode>& held : _nodes) {
                    if (held.Get() == &node) {
                        held = {};
                    }
                }
            }

            SceneNode* FindNode(NodeId id) override {
                for (const IntrusivePtr<SceneNode>& node : _nodes) {
                    if (node && node->GetRuntimeId() == id.value) {
                        return node.Get();
                    }
                }
                return nullptr;
            }

            Optional<NodeId> HandOutNode(SceneNode& node) override {
                if (FindNode(NodeId{node.GetRuntimeId()}) == nullptr) {
                    return std::nullopt;
                }
                return NodeId{node.GetRuntimeId()};
            }

            Optional<ScriptHandle> HandOutComponent(IComponent& component) override {
                const auto handle = _host.Attach(TypedRef::Of(component));
                return handle ? Optional<ScriptHandle>(*handle) : std::nullopt;
            }

        private:
            ScriptHost& _host;
            Vector<IntrusivePtr<SceneNode>> _nodes;
        };

        class ScriptCallTablesTest : public ::testing::Test {
        protected:
            ScriptCallTablesTest() {
                _host.SetLinks(&_links);
                _handle = Require(_host.Attach(TypedRef::Of(_tool), false));
                _links.Add(_node);
                _links.Add(_child);
            }

            template <typename... TArgs>
            std::expected<ScriptValue, ScriptError> Call(StringView method, TArgs&&... args) {
                const Array<ScriptValue, sizeof...(TArgs)> values{ScriptValue(std::forward<TArgs>(args))...};
                _written.clear();
                JsonWriter json(_written);
                JsonStreamSerializer sink(json);
                sink.SetWritesLinks(true);
                auto result = _host.Call(_handle, method, Span<const ScriptValue>(values.data(), values.size()), &_tables, &sink);
                sink.Finish();
                EXPECT_EQ(_tables.Held(), 0U) << "a value of the tables was not released";
                return result;
            }

            /// The code of a call that was refused without running the method
            template <typename... TArgs>
            String Refused(StringView method, TArgs&&... args) {
                const int32_t before = _tool.calls;
                const auto result = Call(method, std::forward<TArgs>(args)...);
                EXPECT_EQ(_tool.calls, before) << String(method).c_str();
                if (result) {
                    return "ok";
                }
                _message = result.error().message;
                return String(EnumUtils<ScriptStatus>::ToString(result.error().code));
            }

            [[nodiscard]] bool Says(StringView part) const {
                return _message.find(String(part)) != String::npos;
            }

            ScriptValue NodeValue(const IntrusivePtr<SceneNode>& node) const {
                return ScriptValue(NodeId{node->GetRuntimeId()});
            }

            /// Leaves first @p depth structs around one another
            ScriptTable Tree(size_t depth) {
                ScriptTable tree = _tables.Struct({{"id", Int(1)}});
                for (size_t i = 1; i < depth; ++i) {
                    tree = _tables.Struct({{"children", _tables.List({tree})}});
                }
                return tree;
            }

            TableTool _tool;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            FakeTables _tables;
            FakeLinks _links{_host};
            IntrusivePtr<SceneNode> _node = New<SceneNode>();
            IntrusivePtr<SceneNode> _child = New<SceneNode>();
            ScriptHandle _handle;
            String _written;
            String _message;
        };

    }  // namespace

    TEST_F(ScriptCallTablesTest, CompileTimeChecks) {}

    TEST_F(ScriptCallTablesTest, AStructIsReadByFieldNameAndAMissingFieldKeepsItsDefault) {
        const ScriptTable leaf = _tables.Struct({{"count", Int(7)}, {"spot", ScriptValue(Vec3{1.0f, 2.0f, 3.0f})}, {"shade", Text("Dark")}});
        const ScriptTable second = _tables.Struct({{"label", Text("second")}});
        const ScriptTable spec = _tables.Struct({{"leaf", leaf}, {"leaves", _tables.List({second})}, {"numbers", _tables.List({Int(4), Int(5)})}, {"maybe", Int(9)}});

        ASSERT_TRUE(Call("Keep", spec).has_value());
        EXPECT_EQ(_tool.kept.leaf.count, 7);
        EXPECT_EQ(_tool.kept.leaf.label, "leaf");
        EXPECT_EQ(_tool.kept.leaf.spot, (Vec3{1.0f, 2.0f, 3.0f}));
        EXPECT_EQ(_tool.kept.leaf.shade, TableShade::Dark);
        ASSERT_EQ(_tool.kept.leaves.size(), 1U);
        EXPECT_EQ(_tool.kept.leaves[0].label, "second");
        EXPECT_EQ(_tool.kept.leaves[0].count, 3);
        EXPECT_EQ(_tool.kept.numbers, (Vector<int32_t>{4, 5}));
        EXPECT_EQ(_tool.kept.maybe, 9);
    }

    TEST_F(ScriptCallTablesTest, AStructAndAListResultGoToTheSinkOfTheCall) {
        const ScriptTable spec = _tables.Struct({{"numbers", _tables.List({Int(4)})}});
        const auto echoed = Call("Echo", spec);
        ASSERT_TRUE(echoed.has_value()) << echoed.error().message.c_str();
        EXPECT_TRUE(std::holds_alternative<std::monostate>(*echoed));
        EXPECT_NE(_written.find("\"numbers\":[4]"), String::npos) << _written.c_str();

        // The out list is the result and no argument
        ASSERT_TRUE(Call("Fill", Int(2)).has_value());
        EXPECT_NE(_written.find("\"result\":[{\"count\":0,"), String::npos) << _written.c_str();
        EXPECT_NE(_written.find("{\"count\":1,"), String::npos) << _written.c_str();
    }

    TEST_F(ScriptCallTablesTest, AnEmptyOptionalStructResultWritesNothing) {
        const auto none = Call("MaybeLeaf");
        ASSERT_TRUE(none.has_value()) << none.error().message.c_str();
        EXPECT_TRUE(std::holds_alternative<std::monostate>(*none));
        EXPECT_EQ(_written.find("result"), String::npos) << _written.c_str();

        ASSERT_TRUE(Call("MaybeLeaf", _tables.Struct({{"count", Int(8)}})).has_value());
        EXPECT_NE(_written.find("\"count\":8"), String::npos) << _written.c_str();
    }

    TEST_F(ScriptCallTablesTest, AKeyAStructDoesNotHaveIsRefused) {
        const ScriptTable leaf = _tables.Struct({{"labell", Text("x")}});
        EXPECT_EQ(Refused("Keep", _tables.Struct({{"leaf", leaf}})), "bad_arguments");
        EXPECT_TRUE(Says("Unknown argument 'spec.leaf.labell', did you mean 'label'?")) << _message.c_str();

        EXPECT_EQ(Refused("Keep", _tables.List({Int(1)})), "bad_arguments");
        EXPECT_TRUE(Says("a key is no name")) << _message.c_str();
    }

    TEST_F(ScriptCallTablesTest, AValueOfAnotherKindIsRefusedUnderItsPath) {
        EXPECT_EQ(Refused("Keep", Int(1)), "bad_arguments");
        EXPECT_TRUE(Says("'spec': the argument takes a table")) << _message.c_str();

        EXPECT_EQ(Refused("Keep", _tables.Struct({{"leaves", _tables.List({_tables.Struct({{"count", Text("x")}})})}})), "bad_arguments");
        EXPECT_TRUE(Says("'spec.leaves[0].count'")) << _message.c_str();

        EXPECT_EQ(Refused("Keep", _tables.Struct({{"leaf", _tables.Struct({{"ratio", Number(11.0)}})}})), "bad_arguments");
        EXPECT_TRUE(Says("'spec.leaf.ratio'")) << _message.c_str();
        EXPECT_EQ(Refused("Keep", _tables.Struct({{"leaf", _tables.Struct({{"spot", Int(1)}})}})), "bad_arguments");
        EXPECT_TRUE(Says("the argument takes a Vec3")) << _message.c_str();
        EXPECT_EQ(Refused("Keep", _tables.Struct({{"numbers", Int(1)}})), "bad_arguments");
        EXPECT_TRUE(Says("the argument takes a list")) << _message.c_str();
        EXPECT_EQ(Refused("Sum", _tables.List({_tables.List({})})), "bad_arguments");
        EXPECT_TRUE(Says("'numbers[0]': the argument takes a scalar")) << _message.c_str();
    }

    TEST_F(ScriptCallTablesTest, AListKeepsEveryElementOrIsRefused) {
        EXPECT_EQ(Held<int64_t>(Call("Sum", _tables.List({Int(1), Int(2), Int(3)}))), 6);

        EXPECT_EQ(Refused("Sum", _tables.List({Int(1), ScriptValue{}})), "bad_arguments");
        EXPECT_TRUE(Says("'numbers[1]': the element is empty")) << _message.c_str();
        EXPECT_EQ(Refused("SumPair", _tables.List({Int(1), Int(2), Int(3)})), "bad_arguments");
        EXPECT_TRUE(Says("at most 2 elements")) << _message.c_str();
    }

    TEST_F(ScriptCallTablesTest, AnElementThatIsNoTableIsReadAsValue) {
        EXPECT_EQ(Held<int64_t>(Call("Weigh", _tables.List({Int(5), _tables.Struct({{"value", Int(2)}, {"weight", Int(10)}})}))), 25);

        // A struct with no `value` has nothing for it to be
        EXPECT_EQ(Refused("Keep", _tables.Struct({{"leaves", _tables.List({Int(1)})}})), "bad_arguments");
        EXPECT_TRUE(Says("'spec.leaves[0]': the argument takes a table")) << _message.c_str();
    }

    TEST_F(ScriptCallTablesTest, ALongListHoldsOneElementPerLevel) {
        const ScriptTable numbers = _tables.List({});
        _tables.Items(numbers).assign(1000, Int(1));
        EXPECT_EQ(Held<int64_t>(Call("Sum", numbers)), 1000);
        EXPECT_LE(_tables.Peak(), 3U);
    }

    TEST_F(ScriptCallTablesTest, DepthAndTheElementsOfOneCallAreBounded) {
        // A struct and its list are two tables
        ASSERT_TRUE(Call("Walk", Tree(ScriptArgumentReader::kMaxDepth / 2)).has_value());
        EXPECT_EQ(Refused("Walk", Tree(ScriptArgumentReader::kMaxDepth / 2 + 1)), "bad_arguments");
        EXPECT_TRUE(Says("nested more than")) << _message.c_str();

        const ScriptTable loop = _tables.Struct({});
        _tables.Fields(loop).push_back({"children", _tables.List({loop})});
        EXPECT_EQ(Refused("Walk", loop), "bad_arguments");

        // One table named many times is read every time
        const ScriptTable leaves = _tables.List({});
        _tables.Items(leaves).assign(ScriptArgumentReader::kMaxElements / 2, ScriptValue(_tables.Struct({})));
        const ScriptTable branch = _tables.Struct({{"children", leaves}});
        ASSERT_TRUE(Call("Walk", _tables.Struct({{"children", _tables.List({branch})}})).has_value());
        EXPECT_EQ(Refused("Walk", _tables.Struct({{"children", _tables.List({branch, branch})}})), "bad_arguments");
        EXPECT_TRUE(Says("hold more than")) << _message.c_str();
    }

    TEST_F(ScriptCallTablesTest, APoolStringFieldNeedsInterningToBeAllowed) {
        const String text = FreshText("a tag a script may not intern");
        EXPECT_EQ(Refused("Tag", _tables.Struct({{"tag", Text(text)}})), "interning");

        _handle = Require(_host.Attach(TypedRef::Of(_tool), true));
        _host.SetInternBytes(0);
        EXPECT_EQ(Refused("Tag", _tables.Struct({{"tag", Text(text)}})), "limit_exceeded");
        _host.SetInternBytes(ScriptHost::kMaxInternedBytes);
        ASSERT_TRUE(Call("Tag", _tables.Struct({{"tag", Text(text)}})).has_value());
        EXPECT_EQ(_tool.tagged.ToStringView(), StringView(text));
    }

    TEST_F(ScriptCallTablesTest, ANodeCrossesAsItsIdWhileAScriptMayReachIt) {
        EXPECT_EQ(Held<NodeId>(Call("Pick", NodeValue(_node))).value, _node->GetRuntimeId());
        EXPECT_EQ(Held<NodeId>(Call("Name", NodeValue(_child))).value, _child->GetRuntimeId());

        EXPECT_EQ(Refused("Pick", Int(1)), "bad_arguments");
        EXPECT_TRUE(Says("the argument takes a node")) << _message.c_str();
        EXPECT_EQ(Refused("Name", Int(1)), "bad_arguments");

        const ScriptValue gone = NodeValue(_node);
        _links.Remove(*_node);
        EXPECT_EQ(Refused("Pick", gone), "bad_arguments");
        EXPECT_TRUE(Says("'node': the node is gone")) << _message.c_str();
        // An id is a number that may outlive its node
        EXPECT_TRUE(Call("Name", gone).has_value());
    }

    TEST_F(ScriptCallTablesTest, AComponentCrossesAsItsHandle) {
        const auto probe = New<TableProbeComponent>();
        const auto other = New<TableOtherComponent>();
        const TableProbeComponent& constant = *probe;
        const ScriptValue mine(Require(_host.Attach(TypedRef::Of(*probe))));
        const ScriptValue foreign(Require(_host.Attach(TypedRef::Of(*other))));
        const ScriptValue frozen(Require(_host.Attach(TypedRef::Of(constant))));
        const ScriptValue tool(_handle);

        EXPECT_EQ(Require(_host.TypeOf(Held<ScriptHandle>(Call("Hold", mine))))->Name(), "TableProbeComponent");

        EXPECT_EQ(Refused("Hold", foreign), "bad_arguments");
        EXPECT_TRUE(Says("is a 'TableOtherComponent', not a 'TableProbeComponent'")) << _message.c_str();
        EXPECT_EQ(Refused("Hold", tool), "bad_arguments");
        EXPECT_TRUE(Says("no component")) << _message.c_str();
        EXPECT_EQ(Refused("Hold", frozen), "bad_arguments");
        EXPECT_TRUE(Says("read-only or hidden")) << _message.c_str();
        ASSERT_TRUE(Call("Read", frozen).has_value());
        EXPECT_EQ(_tool.read, probe.Get());

        ASSERT_TRUE(_host.Detach(std::get<ScriptHandle>(mine)).has_value());
        EXPECT_EQ(Refused("Hold", mine), "bad_arguments");
    }

    TEST_F(ScriptCallTablesTest, LinksInsideAStructAndAListCross) {
        const auto probe = New<TableProbeComponent>();
        const ScriptValue mine(Require(_host.Attach(TypedRef::Of(*probe))));
        const ScriptTable links = _tables.Struct({{"node", NodeValue(_node)}, {"nodes", _tables.List({NodeValue(_child), NodeValue(_node)})}, {"probe", mine}, {"id", NodeValue(_child)}});

        ASSERT_TRUE(Call("Link", links).has_value());
        EXPECT_EQ(_tool.linked.node, _node.Get());
        EXPECT_EQ(_tool.linked.nodes, (Vector<SceneNode*>{_child.Get(), _node.Get()}));
        EXPECT_EQ(_tool.linked.probe, probe.Get());
        EXPECT_EQ(_tool.linked.id.value, _child->GetRuntimeId());

        const ScriptTable stale = _tables.Struct({{"nodes", _tables.List({NodeValue(_node), NodeValue(_child)})}});
        _links.Remove(*_child);
        EXPECT_EQ(Refused("Link", stale), "bad_arguments");
        EXPECT_TRUE(Says("'links.nodes[1]': the node is gone")) << _message.c_str();
    }

    TEST_F(ScriptCallTablesTest, ATypeNoCallCarriesRefusesTheMethodBeforeItRuns) {
        for (const StringView method : {StringView("Deep"), StringView("Frozen"), StringView("FrozenInside")}) {
            EXPECT_EQ(Refused(method), "unsupported_type") << String(method).c_str();
        }
        EXPECT_EQ(Refused("TakeDeep", _tables.Struct({})), "unsupported_type");
    }

    TEST_F(ScriptCallTablesTest, AMethodThatNeedsWhatTheCallDoesNotGiveDoesNotRun) {
        const Array<ScriptValue, 1> table{ScriptValue(_tables.List({}))};
        const Array<ScriptValue, 1> node{NodeValue(_node)};
        const Array<ScriptValue, 1> count{Int(1)};
        const auto code = [](const std::expected<ScriptValue, ScriptError>& result) { return result ? StringView("ok") : EnumUtils<ScriptStatus>::ToString(result.error().code); };

        EXPECT_EQ(code(_host.Call(_handle, "Sum", Span<const ScriptValue>(table.data(), table.size()))), "unsupported_type");
        EXPECT_EQ(code(_host.Call(_handle, "Fill", Span<const ScriptValue>(count.data(), count.size()), &_tables, nullptr)), "unsupported_type");
        _host.SetLinks(nullptr);
        EXPECT_EQ(code(_host.Call(_handle, "Pick", Span<const ScriptValue>(node.data(), node.size()))), "unsupported_type");
        EXPECT_EQ(_tool.calls, 0);
    }

    TEST_F(ScriptCallTablesTest, ASteadyCallWithAStructAllocatesNothing) {
        const Array<ScriptValue, 1> spec{ScriptValue(_tables.Struct({{"leaf", _tables.Struct({{"count", Int(2)}, {"spot", ScriptValue(Vec3{})}})}}))};
        const auto frame = [&] { EXPECT_TRUE(_host.Call(_handle, "Keep", Span<const ScriptValue>(spec.data(), spec.size()), &_tables, nullptr).has_value()); };
        frame();
        ExpectNoAllocations(frame);
    }

}  // namespace BECore::Tests
