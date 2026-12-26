#include <BECore/Control/ControlRoots.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scripting/ScriptArgumentReader.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <Fuzz/FuzzScriptCallInput.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        using ScriptCallInput::Object;
        using ScriptCallInput::Op;
        using ScriptCallInput::Reader;

        /// Handles and property ids an input picks from; the oldest give way
        constexpr size_t kMaxKnown = 32;
        constexpr size_t kMaxFollowed = 8;

        /// Keeps @p value in @p known, over the oldest one when the list is full
        template <typename T>
        void Keep(Vector<T>& known, size_t& next, T value) {
            if (known.size() < kMaxKnown) {
                known.push_back(value);
            } else {
                known[next++ % kMaxKnown] = value;
            }
        }

        /// The objects the host reaches
        struct Objects {
            ProbeState state = MakeFilledProbe();
            ProbeCalls calls;
            ProbeScript script;

            [[nodiscard]] TypedRef Ref(Object object) {
                switch (object) {
                    case Object::Probe:
                        return MakeProbeRef(state);
                    case Object::Calls:
                        return MakeProbeRef(calls);
                    case Object::Script:
                        return MakeProbeRef(script);
                }
                return {};
            }

            [[nodiscard]] uint64_t Digest() const {
                FuzzDigest hasher;
                hasher.Add(DigestProbe(state));
                hasher.Add(DigestProbe(calls));
                hasher.Add(DigestProbe(script));
                return hasher.Value();
            }
        };

        /// A followed object that can die and can end its own handle when it is told of a write
        class FollowedProbe final : public IScriptObject {
        public:
            FollowedProbe(TypedRef object, IScriptHost& host) : _object(object), _host(host) {}

            TypedRef Resolve() override {
                return gone ? TypedRef{} : _object;
            }

            void OnWritten(StringView field) override {
                FUZZ_CHECK(!field.empty());
                if (std::exchange(detachOnWrite, false)) {
                    ended = _host.Detach(handle).has_value();
                }
            }

            ScriptHandle handle;
            bool gone = false;
            bool detachOnWrite = false;
            bool ended = false;

        private:
            TypedRef _object;
            IScriptHost& _host;
        };

        /// Asks of the tables one input may make: a table that holds itself is read as long as the host lets it
        constexpr size_t kMaxTableReads = 4096;

        /// The tables of a binding, made of the input: an entry is a field by its name and an element by its place
        class InputTables final : public IScriptValues {
        public:
            using Entries = Vector<Pair<StringView, ScriptValue>>;

            void Add(Entries entries) {
                if (_tables.size() < ScriptCallInput::kMaxTables) {
                    _tables.push_back(std::move(entries));
                }
            }

            std::expected<ScriptValue, ScriptError> Field(ScriptTable table, StringView name, Optional<MathType> /*math*/) override {
                const Entries* entries = Ask(table);
                if (entries == nullptr) {
                    return Refusal();
                }
                for (const auto& [key, value] : *entries) {
                    if (key == name) {
                        ++_held;
                        return value;
                    }
                }
                return ScriptValue{};
            }

            std::expected<size_t, ScriptError> Size(ScriptTable table) override {
                const Entries* entries = Ask(table);
                if (entries == nullptr) {
                    return Refusal();
                }
                return entries->size();
            }

            std::expected<ScriptValue, ScriptError> Element(ScriptTable table, size_t index, Optional<MathType> /*math*/) override {
                const Entries* entries = Ask(table);
                if (entries == nullptr) {
                    return Refusal();
                }
                // Only what `Size` counted is asked for
                FUZZ_CHECK(index < entries->size());
                ++_held;
                return (*entries)[index].second;
            }

            std::expected<void, ScriptError> Keys(ScriptTable table, FunctionRef<bool(StringView)> visitor) override {
                const Entries* entries = Ask(table);
                if (entries == nullptr) {
                    return Refusal();
                }
                for (const auto& entry : *entries) {
                    if (!visitor(entry.first)) {
                        break;
                    }
                }
                return {};
            }

            size_t Mark() override {
                return _held;
            }

            void Release(size_t mark) override {
                FUZZ_CHECK(mark <= _held);
                _held = mark;
            }

            /// No value is left held, and no more than a field and an element per level ever were
            void CheckReleased() const {
                FUZZ_CHECK(_held == 0);
            }

        private:
            const Entries* Ask(ScriptTable table) {
                FUZZ_CHECK(_held <= 2 * ScriptArgumentReader::kMaxDepth + 2);
                if (_tables.empty() || _reads >= kMaxTableReads) {
                    return nullptr;
                }
                ++_reads;
                return &_tables[table.id % _tables.size()];
            }

            static std::unexpected<ScriptError> Refusal() {
                return std::unexpected(ScriptError{ScriptStatus::limit_exceeded, String("there is no such table")});
            }

            Vector<Entries> _tables;
            size_t _held = 0;
            size_t _reads = 0;
        };

        /// Two nodes a third of the ids name each, and no component handle to hand out
        class InputLinks final : public IScriptLinks {
        public:
            SceneNode* FindNode(NodeId id) override {
                const uint64_t pick = id.value % (std::size(_nodes) + 1);
                return pick == 0 ? nullptr : _nodes[pick - 1].Get();
            }

            Optional<NodeId> HandOutNode(SceneNode& node) override {
                return NodeId{node.GetRuntimeId()};
            }

            Optional<ScriptHandle> HandOutComponent(IComponent& /*component*/) override {
                return std::nullopt;
            }

        private:
            IntrusivePtr<SceneNode> _nodes[2] = {New<SceneNode>(), New<SceneNode>()};
        };

        /// A refusal has a message
        template <typename T>
        bool Accepted(const std::expected<T, ScriptError>& result) {
            if (result.has_value()) {
                return true;
            }
            FUZZ_CHECK(!result.error().message.empty());
            return false;
        }

        void ExpectStale(IScriptHost& host, ScriptHandle handle) {
            const auto type = host.TypeOf(handle);
            FUZZ_CHECK(!Accepted(type));
            FUZZ_CHECK(type.error().code == ScriptStatus::stale_handle);
        }

        /// Reads the text a host gave while it is still valid, so a view of freed memory is a finding
        void Touch(const ScriptValue& value) {
            if (const StringView* text = std::get_if<StringView>(&value)) {
                FuzzDigest hasher;
                hasher.AddText(*text);
            }
            if (const ScriptColor* color = std::get_if<ScriptColor>(&value)) {
                FuzzDigest hasher;
                hasher.AddText(color->token);
            }
        }

    }  // namespace

    void FuzzScriptCall(const uint8_t* data, size_t size) {
        Objects objects;
        ControlRoots roots;
        for (const Object object : EnumUtils<Object>::Values()) {
            roots.Register(ScriptCallInput::kNames[static_cast<size_t>(object)], ControlRoot{[&objects, object] { return objects.Ref(object); }, false});
        }
        ScriptHost host(roots);
        InputTables tables;
        InputLinks links;
        host.SetLinks(&links);

        Vector<ScriptHandle> handles;
        Vector<ScriptHandle> detached;
        Vector<ScriptPropertyId> properties;
        Vector<IntrusivePtr<FollowedProbe>> followed;
        size_t nextHandle = 0;
        size_t nextProperty = 0;

        const auto keep = [&](const std::expected<ScriptHandle, ScriptError>& handle) {
            if (Accepted(handle)) {
                Keep(handles, nextHandle, *handle);
            }
        };
        const auto read = [&](const std::expected<ScriptValue, ScriptError>& value) {
            if (!Accepted(value)) {
                return false;
            }
            Touch(*value);
            if (const ScriptHandle* child = std::get_if<ScriptHandle>(&*value)) {
                Keep(handles, nextHandle, *child);
            }
            return true;
        };

        Reader reader(data, size);
        for (size_t operation = 0; operation < ScriptCallInput::kMaxOperations && !reader.Done(); ++operation) {
            const auto op = static_cast<Op>(reader.Byte() % EnumUtils<Op>::Count());
            const uint64_t before = objects.Digest();
            // Whether the operation wrote to an object: only an accepted write or call may
            bool changed = false;

            const auto property = [&]() {
                const uint8_t selector = reader.Byte();
                if (selector >= ScriptCallInput::kForgedFrom || properties.empty()) {
                    return ScriptPropertyId{selector};
                }
                return properties[selector % properties.size()];
            };

            switch (op) {
                case Op::Root:
                    keep(host.Root(reader.Name()));
                    break;
                case Op::Attach:
                    keep(host.Attach(objects.Ref(static_cast<Object>(reader.Byte() % EnumUtils<Object>::Count()))));
                    break;
                case Op::Follow: {
                    const TypedRef object = objects.Ref(static_cast<Object>(reader.Byte() % EnumUtils<Object>::Count()));
                    if (followed.size() < kMaxFollowed) {
                        IntrusivePtr<FollowedProbe> probe = New<FollowedProbe>(object, host);
                        const auto handle = host.Follow(probe);
                        keep(handle);
                        if (handle) {
                            probe->handle = *handle;
                            followed.push_back(std::move(probe));
                        }
                    }
                    break;
                }
                case Op::Child: {
                    const ScriptHandle parent = reader.Handle(handles);
                    keep(host.Child(parent, reader.Name()));
                    break;
                }
                case Op::TypeOf:
                    static_cast<void>(Accepted(host.TypeOf(reader.Handle(handles))));
                    break;
                case Op::ResolveProperty: {
                    const auto type = host.TypeOf(reader.Handle(handles));
                    const StringView path = reader.Name();
                    if (Accepted(type)) {
                        static_cast<void>(host.MathTypeAt(**type, path));
                        if (const auto id = host.ResolveProperty(**type, path); Accepted(id)) {
                            Keep(properties, nextProperty, *id);
                        }
                    }
                    break;
                }
                case Op::Get: {
                    const ScriptHandle handle = reader.Handle(handles);
                    read(host.Get(handle, reader.Name()));
                    break;
                }
                case Op::GetById: {
                    const ScriptHandle handle = reader.Handle(handles);
                    read(host.Get(handle, property()));
                    break;
                }
                case Op::Set: {
                    const ScriptHandle handle = reader.Handle(handles);
                    const StringView path = reader.Name();
                    const ScriptValue value = reader.Value(handles);
                    changed = Accepted(host.Set(handle, path, value));
                    break;
                }
                case Op::SetById: {
                    const ScriptHandle handle = reader.Handle(handles);
                    const ScriptPropertyId id = property();
                    const ScriptValue value = reader.Value(handles);
                    changed = Accepted(host.Set(handle, id, value));
                    break;
                }
                case Op::Call: {
                    const ScriptHandle handle = reader.Handle(handles);
                    const StringView method = reader.Name();
                    const size_t count = reader.Byte() % (ScriptCallInput::kMaxArguments + 1);
                    Array<ScriptValue, ScriptCallInput::kMaxArguments> arguments;
                    for (size_t i = 0; i < count; ++i) {
                        arguments[i] = reader.Value(handles);
                    }
                    BinarySerializer result;
                    changed = read(host.Call(handle, method, Span<const ScriptValue>(arguments.data(), count), &tables, &result));
                    tables.CheckReleased();
                    break;
                }
                case Op::Table: {
                    InputTables::Entries entries(reader.Byte() % (ScriptCallInput::kMaxTableEntries + 1));
                    for (auto& [name, value] : entries) {
                        name = reader.Name();
                        value = reader.Value(handles);
                    }
                    tables.Add(std::move(entries));
                    break;
                }
                case Op::Detach: {
                    const ScriptHandle handle = reader.Handle(handles);
                    if (Accepted(host.Detach(handle))) {
                        detached.push_back(handle);
                        ExpectStale(host, handle);
                    }
                    break;
                }
                case Op::Gone:
                case Op::DetachOnWrite: {
                    const uint8_t index = reader.Byte();
                    if (followed.empty()) {
                        break;
                    }
                    FollowedProbe& probe = *followed[index % followed.size()];
                    if (op == Op::DetachOnWrite) {
                        probe.detachOnWrite = true;
                        break;
                    }
                    probe.gone = !probe.gone;
                    if (probe.gone) {
                        ExpectStale(host, probe.handle);
                    }
                    break;
                }
            }

            if (!changed) {
                FUZZ_CHECK(objects.Digest() == before);
            }
        }

        // A handle that has ended stays ended, whatever took its slot since
        for (const IntrusivePtr<FollowedProbe>& probe : followed) {
            if (probe->ended) {
                detached.push_back(probe->handle);
            }
        }
        for (const ScriptHandle handle : detached) {
            ExpectStale(host, handle);
        }
    }

}  // namespace BECore::Fuzz
