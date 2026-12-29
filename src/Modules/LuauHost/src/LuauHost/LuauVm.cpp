#include "LuauVm.h"

#include <BECore/Reflection/MethodCall.h>
#include <BECore/Utils/AsciiText.h>
#include <Events/EventsByName.h>
#include <Luau/Common.h>
#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauSandbox.h>
#include <LuauHost/LuauTableWriter.h>
#include <LuauHost/LuauValues.h>
#include <LuauHost/ScriptProfiler.h>
#include <cstdlib>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <new>

#if BE_PROFILER_ALLOC
#include <BECore/Profiler/Alloc/AllocTracker.h>
#endif

LUAU_DYNAMIC_FASTFLAG(LuauGcHeapShrinkFix)

namespace BECore {

    namespace {

        constexpr size_t kBytesPerKilobyte = 1024;

        /// The stack slots an entry of the VM pushes: the handler, the function, its arguments (an instance with every built-in method) and results
        constexpr int kEntrySlots = 32;

        /// Before the first state: off, the collector's pacer takes a heap that shrank for a huge allocation rate, whose cast and sum overflow
        void EnableHeapShrinkFix() {
            // Set on the first call: a static of the file could run before the flag's own constructor, which would put the default back
            [[maybe_unused]] static const bool enabled = (DFFlag::LuauGcHeapShrinkFix.value = true);
        }

        // The functions below are plain `lua_CFunction`s with no C++ object that a longjmp could skip (CLAUDE.md)

        /// Whether @p message starts with `<source>:<line>`
        bool StartsWithPosition(StringView message, StringView source) {
            return message.size() > source.size() + 1 && message.substr(0, source.size()) == source && message[source.size()] == ':' && AsciiText::IsDigit(message[source.size() + 1]);
        }

        LuauGuard& GuardOf(lua_State* state) {
            return static_cast<LuauBinding*>(lua_callbacks(state)->userdata)->Guard();
        }

        /// The VM's interrupt, at every safepoint of a script: counts it against the budgets and raises when one is spent
        void Interrupt(lua_State* state, int gc) {
            // A step of the collector reports its state in `gc` and is no safepoint of the script's code
            if (gc >= 0) {
                return;
            }
            ScriptProfiler::Safepoint(state);
            LuauGuard& guard = GuardOf(state);
            if (!guard.Step()) {
                return;
            }
            // Unenforced, so that the message fits a VM at its cap
            const bool enforced = guard.Suspend();
            lua_rawcheckstack(state, 1);
            const String& message = guard.Message(state);
            lua_pushlstring(state, message.data(), message.size());
            guard.Resume(enforced);
            lua_error(state);
        }

        /// The error handler: `chunk:line: message`, then the stack when @p TTraced. A message with a position of a running chunk keeps it
        template <bool TTraced>
        int Traceback(lua_State* state) {
            LuauGuard& guard = GuardOf(state);
            const bool enforced = guard.Suspend();
            // What a tripped limit ends in is its message, whatever the script or the VM raised after it
            const bool tripped = guard.Tripped() != LuauLimit::None;
            if (tripped) {
                const String& limit = guard.Message(state);
                lua_pushlstring(state, limit.data(), limit.size());
                lua_replace(state, 1);
            }
            if (lua_isstring(state, 1) == 0) {
                lua_pushstring(state, "the error value is a ");
                lua_pushstring(state, lua_typename(state, lua_type(state, 1)));
                lua_concat(state, 2);
                lua_replace(state, 1);
            }
            size_t size = 0;
            const char* text = lua_tolstring(state, 1, &size);
            const StringView message(text, size);

            // By level: the name of a long chunk sits in the record itself, so a copy of it would dangle
            int innermost = 0;
            // The line of a limit may be a coroutine's, which this stack does not show
            bool positioned = tripped && guard.HasPosition();
            lua_Debug frame = {};
            for (int level = 1; !positioned && lua_getinfo(state, level, "sl", &frame) != 0; ++level) {
                if (frame.currentline <= 0) {
                    continue;
                }
                positioned = StartsWithPosition(message, frame.short_src);
                innermost = innermost != 0 ? innermost : level;
            }
            int parts = 0;
            if (!positioned && innermost != 0 && lua_getinfo(state, innermost, "sl", &frame) != 0) {
                lua_pushstring(state, frame.short_src);
                lua_pushstring(state, ":");
                lua_pushinteger(state, frame.currentline);
                lua_pushstring(state, ": ");
                parts += 4;
            }
            lua_pushvalue(state, 1);
            // The first line of the trace is this handler
            const char* trace = TTraced ? std::strchr(lua_debugtrace(state), '\n') : nullptr;
            ++parts;
            if (trace != nullptr && trace[1] != '\0') {
                const size_t length = std::strlen(trace);
                lua_pushlstring(state, trace, trace[length - 1] == '\n' ? length - 1 : length);
                ++parts;
            }
            lua_concat(state, parts);
            guard.Resume(enforced);
            return 1;
        }

        /// `(object, name, ...)` calls `object[name](object, ...)`, the lookup inside the protected call, and returns @p TResults of it
        template <int TResults>
        int Trampoline(lua_State* state) {
            const int count = lua_gettop(state);
            lua_pushvalue(state, 2);
            lua_gettable(state, 1);
            if (!lua_isfunction(state, -1)) {
                lua_pushstring(state, "there is no method '");
                lua_pushvalue(state, 2);
                lua_pushstring(state, "'");
                lua_concat(state, 3);
                lua_error(state);
            }
            lua_insert(state, 1);
            lua_remove(state, 3);
            lua_call(state, count - 1, TResults);
            return lua_gettop(state);
        }

        /// `(object, name)`: whether `object[name]` is a function
        int Lookup(lua_State* state) {
            lua_gettable(state, 1);
            lua_pushboolean(state, lua_isfunction(state, -1) ? 1 : 0);
            return 1;
        }

        /// `(object, name, value, ...)`: makes each value the field `object[name]`, unless the object or what it inherits has one
        int Define(lua_State* state) {
            const int count = lua_gettop(state);
            for (int name = 2; name < count; name += 2) {
                lua_pushvalue(state, name);
                lua_gettable(state, 1);
                if (lua_isnil(state, -1)) {
                    lua_pushvalue(state, name);
                    lua_pushvalue(state, name + 1);
                    lua_rawset(state, 1);
                }
                lua_pop(state, 1);
            }
            return 0;
        }

        /// The event of a delivery, as `Deliver` takes it
        struct Payload {
            const EventView* event = nullptr;
            const TypeRegistry* registry = nullptr;
            LuauBinding* binding = nullptr;
        };

        /// `(payload, function, self)` calls `function(self, table)`, the table built inside the protected call
        int Deliver(lua_State* state) {
            const auto* payload = static_cast<const Payload*>(lua_touserdata(state, 1));
            // The serializer of the event is C++ code a memory error must not jump over
            LuauGuard& guard = GuardOf(state);
            const bool enforced = guard.Suspend();
            const auto pushNode = [state, payload](uint64_t node) { payload->binding->PushNodeById(state, node); };
            PushLuauTable(state, payload->event->Type(), payload->event->Address(), *payload->registry, pushNode);
            guard.Resume(enforced);
            lua_call(state, 2, 0);
            return 0;
        }

        int Reference(lua_State* state, lua_CFunction function, const char* name) {
            lua_pushcfunction(state, function, name);
            const int id = lua_ref(state, -1);
            lua_pop(state, 1);
            return id;
        }

        /// Compiles @p source and pushes the function of the chunk, or the message of why there is none
        int Load(lua_State* state, StringView chunkName, StringView source) {
            size_t size = 0;
            char* bytecode = luau_compile(source.data(), source.size(), nullptr, &size);
            // '=' keeps the name as it is in the messages
            const String chunk = Format("={}", chunkName);
            const int status = luau_load(state, chunk.c_str(), bytecode, size, 0);
            std::free(bytecode);
            return status;
        }

    }  // namespace

    LuauVm::LuauVm(ScriptHost& host, ILuauInstanceHost* instances, const LuauLimits& limits) : _guard(limits), _binding(MakeUnique<LuauBinding>(host, instances, _guard)) {
        EnableHeapShrinkFix();
        _state = lua_newstate(&LuauVm::Allocate, this);
        luaL_openlibs(_state);
        InstallBoundedLuauLibrary(_state);
        _traceback = Reference(_state, &Traceback<true>, "bagi.traceback");
        _trampoline = Reference(_state, &Trampoline<1>, "bagi.call");
        _position = Reference(_state, &Traceback<false>, "bagi.position");
        _trampolineAll = Reference(_state, &Trampoline<LUA_MULTRET>, "bagi.callAll");
        _lookup = Reference(_state, &Lookup, "bagi.lookup");
        _define = Reference(_state, &Define, "bagi.define");
        _deliver = Reference(_state, &Deliver, "bagi.deliver");
        _binding->Install(_state);
        SandboxLuauState(_state);
        lua_callbacks(_state)->interrupt = &Interrupt;
    }

    LuauVm::~LuauVm() {
        lua_close(_state);
    }

    std::expected<void, String> LuauVm::Run(StringView chunkName, StringView source) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        int status = Load(frame->thread, chunkName, source);
        if (status == LUA_OK) {
            status = Protected(*frame, 0, 0, LuauAllowance::Call);
        }
        return Finish(*frame, status);
    }

    std::expected<void, String> LuauVm::CallGlobal(StringView name) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_pushlstring(frame->thread, name.data(), name.size());
        lua_rawget(frame->thread, LUA_GLOBALSINDEX);
        if (!lua_isfunction(frame->thread, -1)) {
            lua_settop(frame->thread, frame->top);
            return std::unexpected(Format("there is no function '{}'", ShownName(name)));
        }
        return Finish(*frame, Protected(*frame, 0, 0, LuauAllowance::Call));
    }

    std::expected<LuauRef, String> LuauVm::LoadClass(StringView chunkName, StringView source) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        int status = Load(frame->thread, chunkName, source);
        if (status == LUA_OK) {
            status = Protected(*frame, 0, 1, LuauAllowance::Call);
        }
        if (status != LUA_OK) {
            return std::unexpected(Finish(*frame, status).error());
        }
        if (!lua_istable(frame->thread, -1)) {
            String error = Format("{}: the chunk returns a {}, not the table of the script's class", chunkName, lua_typename(frame->thread, lua_type(frame->thread, -1)));
            lua_settop(frame->thread, frame->top);
            return std::unexpected(std::move(error));
        }
        LuauRef scriptClass = Keep(frame->thread);
        lua_settop(frame->thread, frame->top);
        return scriptClass;
    }

    std::expected<LuauRef, String> LuauVm::NewInstance(const LuauRef& scriptClass, uint32_t id) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_State* thread = frame->thread;
        lua_getref(thread, scriptClass._id);
        if (!lua_istable(thread, -1)) {
            lua_settop(thread, frame->top);
            return std::unexpected(String("there is no class to make an instance of"));
        }
        lua_createtable(thread, 0, 0);
        lua_createtable(thread, 0, 1);
        lua_pushvalue(thread, -3);
        lua_setfield(thread, -2, "__index");
        lua_setmetatable(thread, -2);
        LuauRef instance = Keep(thread);
        lua_settop(thread, frame->top);
        if (id != 0) {
            // Protected: asking the class for a member may run its `__index`
            lua_getref(thread, _define);
            lua_getref(thread, instance._id);
            const int methods = _binding->PushInstanceMethods(thread, id);
            if (const auto defined = Finish(*frame, Protected(*frame, methods + 1, 0, LuauAllowance::Call)); !defined) {
                return std::unexpected(defined.error());
            }
        }
        return instance;
    }

    std::expected<void, String> LuauVm::SetMember(const LuauRef& object, StringView name, const ScriptValue& value) {
        return SetRaw(object, name, [&value](lua_State* thread) -> Optional<String> {
            if (const Optional<LeafRefusal> refusal = PushLuauValue(thread, value)) {
                return String(refusal->reason);
            }
            return std::nullopt;
        });
    }

    std::expected<void, String> LuauVm::SetNodeMember(const LuauRef& object, StringView name, Optional<uint64_t> node) {
        return SetRaw(object, name, [this, node](lua_State* thread) -> Optional<String> {
            if (node) {
                _binding->PushNode(thread, *node);
            } else {
                lua_pushnil(thread);
            }
            return std::nullopt;
        });
    }

    std::expected<void, String> LuauVm::SetNodeListMember(const LuauRef& object, StringView name, const Vector<uint64_t>& nodes) {
        return SetRaw(object, name, [this, &nodes](lua_State* thread) -> Optional<String> {
            lua_createtable(thread, static_cast<int>(nodes.size()), 0);
            for (size_t i = 0; i < nodes.size(); ++i) {
                _binding->PushNode(thread, nodes[i]);
                lua_rawseti(thread, -2, static_cast<int>(i + 1));
            }
            return std::nullopt;
        });
    }

    std::expected<void, String> LuauVm::SetRaw(const LuauRef& object, StringView name, FunctionRef<Optional<String>(lua_State*)> push) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_State* thread = frame->thread;
        lua_getref(thread, object._id);
        // Outside a protected call nothing may raise, and a raw write of a frozen table does
        if (!lua_istable(thread, -1) || lua_getreadonly(thread, -1) != 0) {
            lua_settop(thread, frame->top);
            return std::unexpected(Format("field '{}' cannot be set: the instance is frozen", name));
        }
        lua_pushlstring(thread, name.data(), name.size());
        if (Optional<String> refusal = push(thread)) {
            lua_settop(thread, frame->top);
            return std::unexpected(std::move(*refusal));
        }
        lua_rawset(thread, -3);
        lua_settop(thread, frame->top);
        return {};
    }

    std::expected<bool, String> LuauVm::HasMethod(const LuauRef& object, StringView name) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_State* thread = frame->thread;
        lua_getref(thread, _lookup);
        lua_getref(thread, object._id);
        lua_pushlstring(thread, name.data(), name.size());
        const int status = Protected(*frame, 2, 1, LuauAllowance::Call);
        if (status != LUA_OK) {
            return std::unexpected(Finish(*frame, status).error());
        }
        const bool has = lua_toboolean(thread, -1) != 0;
        lua_settop(thread, frame->top);
        return has;
    }

    std::expected<void, String> LuauVm::CallMethod(const LuauRef& object, StringView method, LuauAllowance allowance) {
        const auto frame = EnterMethod(object, method);
        if (!frame) {
            return std::unexpected(frame.error());
        }
        return FinishMethod(*frame, 0, allowance);
    }

    std::expected<void, String> LuauVm::CallMethod(const LuauRef& object, StringView method, double argument) {
        const auto frame = EnterMethod(object, method);
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_pushnumber(frame->thread, argument);
        return FinishMethod(*frame, 1, LuauAllowance::Frame);
    }

    std::expected<void, String> LuauVm::CallMethod(const LuauRef& object, StringView method, const LuauRef& argument, LuauAllowance allowance) {
        const auto frame = EnterMethod(object, method);
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_getref(frame->thread, argument._id);
        return FinishMethod(*frame, 1, allowance);
    }

    std::expected<void, String> LuauVm::CallWithEvent(const LuauRef& function, const LuauRef& self, const EventView& event) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_State* thread = frame->thread;
        Payload payload{&event, &_binding->Host().Registry(), _binding.get()};
        lua_getref(thread, _deliver);
        lua_pushlightuserdata(thread, &payload);
        lua_getref(thread, function._id);
        lua_getref(thread, self._id);
        return Finish(*frame, Protected(*frame, 3, 0, LuauAllowance::Frame));
    }

    std::expected<void, String> LuauVm::CallWithArguments(const LuauRef& function, const LuauRef& self, LuauArguments arguments) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_State* thread = frame->thread;
        if (lua_checkstack(thread, arguments.count + kEntrySlots) == 0) {
            return std::unexpected(String("the script stack is full"));
        }
        lua_getref(thread, function._id);
        lua_getref(thread, self._id);
        // Places of the frame the thread is in, which what is pushed above does not move
        for (int i = 0; i < arguments.count; ++i) {
            lua_pushvalue(thread, arguments.first + i);
        }
        return Finish(*frame, Protected(*frame, arguments.count + 1, 0, LuauAllowance::Frame));
    }

    std::expected<int, String> LuauVm::CallForAll(const LuauRef& object, StringView method, LuauArguments arguments) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_State* thread = frame->thread;
        if (lua_checkstack(thread, arguments.count + kEntrySlots) == 0) {
            return std::unexpected(String("the script stack is full"));
        }
        lua_getref(thread, _trampolineAll);
        lua_getref(thread, object._id);
        lua_pushlstring(thread, method.data(), method.size());
        for (int i = 0; i < arguments.count; ++i) {
            lua_pushvalue(thread, arguments.first + i);
        }
        const int status = Protected(*frame, arguments.count + 2, LUA_MULTRET, LuauAllowance::Frame, false);
        if (status != LUA_OK) {
            return std::unexpected(Finish(*frame, status).error());
        }
        // The handler stays under the results
        lua_remove(thread, frame->top + 1);
        return lua_gettop(thread) - frame->top;
    }

    std::expected<LuauRef, String> LuauVm::CallForValue(const LuauRef& object, StringView method, LuauAllowance allowance) {
        const auto frame = EnterMethod(object, method);
        if (!frame) {
            return std::unexpected(frame.error());
        }
        const int status = Protected(*frame, 2, 1, allowance);
        if (status != LUA_OK) {
            return std::unexpected(Finish(*frame, status).error());
        }
        LuauRef value = Keep(frame->thread);
        lua_settop(frame->thread, frame->top);
        return value;
    }

    Optional<String> LuauVm::CheckSyntax(StringView chunkName, StringView source) {
        // A state of its own: a loaded chunk is dropped unrun, and no VM is needed to check a file
        EnableHeapShrinkFix();
        lua_State* state = luaL_newstate();
        Optional<String> error;
        if (Load(state, chunkName, source) != LUA_OK) {
            size_t size = 0;
            const char* text = lua_tolstring(state, -1, &size);
            error = String(text, size);
        }
        lua_close(state);
        return error;
    }

    std::expected<void, String> LuauVm::SetGlobal(StringView name, ScriptHandle object) {
        if (auto type = _binding->Host().TypeOf(object); !type) {
            return std::unexpected(std::move(type.error().message));
        }
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        lua_State* thread = frame->thread;
        // A script can freeze the table of its globals, and a write outside a protected call would then panic
        if (lua_getreadonly(thread, LUA_GLOBALSINDEX) != 0) {
            return std::unexpected(Format("the globals are frozen: '{}' is not set", ShownName(name)));
        }
        lua_pushlstring(thread, name.data(), name.size());
        _binding->PushObject(thread, object);
        lua_rawset(thread, LUA_GLOBALSINDEX);
        return {};
    }

    std::expected<void, String> LuauVm::Access(const LuauRef& value, FunctionRef<void(lua_State*)> access) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        const bool enforced = _guard.Suspend();
        lua_getref(frame->thread, value._id);
        access(frame->thread);
        lua_settop(frame->thread, frame->top);
        _guard.Resume(enforced);
        return {};
    }

    void LuauVm::CollectGarbage() {
        lua_gc(_state, LUA_GCCOLLECT, 0);
    }

    void LuauVm::SetGarbageCollection(bool running) {
        lua_gc(_state, running ? LUA_GCRESTART : LUA_GCSTOP, 0);
    }

    LuauMemoryStats LuauVm::GetMemoryStats() const {
        LuauMemoryStats stats = _stats;
        stats.heapBytes = static_cast<size_t>(lua_gc(_state, LUA_GCCOUNT, 0)) * kBytesPerKilobyte + static_cast<size_t>(lua_gc(_state, LUA_GCCOUNTB, 0));
        return stats;
    }

    void* LuauVm::Allocate(void* vm, void* block, size_t oldSize, size_t newSize) {
        auto* const self = static_cast<LuauVm*>(vm);
        LuauMemoryStats& stats = self->_stats;
        const size_t released = block != nullptr ? oldSize : 0;
        void* grown = nullptr;
        if (newSize != 0) {
            // Null is Luau's "not enough memory", and the old block stays as it was
            if (newSize > released && !self->_guard.AllowGrowth(stats.liveBytes, newSize - released, newSize)) {
                return nullptr;
            }
#if BE_PROFILER_ALLOC
            AllocTracker::SetNextName("luau");
#endif
            grown = ::operator new(newSize);
            ++stats.allocations;
            stats.allocatedBytes += newSize;
            ++stats.liveBlocks;
            if (block != nullptr) {
                std::memcpy(grown, block, oldSize < newSize ? oldSize : newSize);
            }
        }
        if (block != nullptr) {
            --stats.liveBlocks;
            ::operator delete(block);
        }
        stats.liveBytes = stats.liveBytes + newSize - released;
        return grown;
    }

    std::expected<LuauVm::Frame, String> LuauVm::Enter() {
        lua_State* thread = _binding->Running() != nullptr ? _binding->Running() : _state;
        if (lua_checkstack(thread, kEntrySlots) == 0) {
            return std::unexpected(String("the script stack is full"));
        }
        return Frame{thread, lua_gettop(thread)};
    }

    std::expected<LuauVm::Frame, String> LuauVm::EnterMethod(const LuauRef& object, StringView method) {
        auto frame = Enter();
        if (frame) {
            lua_getref(frame->thread, _trampoline);
            lua_getref(frame->thread, object._id);
            lua_pushlstring(frame->thread, method.data(), method.size());
        }
        return frame;
    }

    int LuauVm::Protected(const Frame& frame, int arguments, int results, LuauAllowance allowance, bool traced) {
        lua_State* thread = frame.thread;
        lua_getref(thread, traced ? _traceback : _position);
        lua_insert(thread, -(arguments + 2));
        const int handler = lua_gettop(thread) - arguments - 1;
        if (_guard.TakeCollectionDue()) {
            CollectGarbage();
        }
        const bool enforced = _guard.Enter(allowance);
        ScriptProfiler::EnterVm();
        const int status = lua_pcall(thread, arguments, results, handler);
        _guard.Leave(enforced);
        if (_guard.Tripped() == LuauLimit::None) {
            return status;
        }
        // A call that returned normally, or with an error of the script's own, after a limit tripped is that limit's error still
        const String& limit = _guard.Message(thread);
        if (status != LUA_OK) {
            size_t size = 0;
            const char* text = lua_tolstring(thread, -1, &size);
            if (text != nullptr && StringView(text, size).find(StringView(limit.data(), limit.size())) != StringView::npos) {
                return status;
            }
        }
        lua_settop(thread, handler);
        lua_pushlstring(thread, limit.data(), limit.size());
        return LUA_ERRRUN;
    }

    std::expected<void, String> LuauVm::Finish(const Frame& frame, int status) {
        lua_State* thread = frame.thread;
        if (status == LUA_OK) {
            lua_settop(thread, frame.top);
            return {};
        }
        String error;
        if (lua_type(thread, -1) == LUA_TSTRING) {
            size_t size = 0;
            const char* text = lua_tolstring(thread, -1, &size);
            error.assign(text, size);
        } else {
            error = Format("the error value is a {}", lua_typename(thread, lua_type(thread, -1)));
        }
        lua_settop(thread, frame.top);
        return std::unexpected(std::move(error));
    }

    std::expected<void, String> LuauVm::FinishMethod(const Frame& frame, int arguments, LuauAllowance allowance) {
        // The object and the name come before the arguments
        return Finish(frame, Protected(frame, arguments + 2, 0, allowance));
    }

    LuauRef LuauVm::Keep(lua_State* thread) {
        if (lua_isnil(thread, -1)) {
            return {};
        }
        return LuauRef(_state, lua_ref(thread, -1));
    }

}  // namespace BECore
