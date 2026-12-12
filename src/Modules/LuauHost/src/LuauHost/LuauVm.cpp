#include "LuauVm.h"

#include <BECore/Reflection/MethodCall.h>
#include <LuauHost/LuauBinding.h>
#include <cstdlib>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <new>

#if BE_PROFILER_ALLOC
#include <BECore/Profiler/Alloc/AllocTracker.h>
#endif

namespace BECore {

    namespace {

        constexpr size_t kBytesPerKilobyte = 1024;

    }  // namespace

    LuauVm::LuauVm(IScriptHost& host) : _binding(MakeUnique<LuauBinding>(host)) {
        _state = lua_newstate(&LuauVm::Allocate, this);
        luaL_openlibs(_state);
        _binding->Install(_state);
    }

    LuauVm::~LuauVm() {
        lua_close(_state);
    }

    std::expected<void, String> LuauVm::Run(StringView chunkName, StringView source) {
        size_t size = 0;
        char* bytecode = luau_compile(source.data(), source.size(), nullptr, &size);
        // '=' keeps the name as it is in the messages
        const String chunk = Format("={}", chunkName);
        const int top = lua_gettop(_state);
        int status = luau_load(_state, chunk.c_str(), bytecode, size, 0);
        std::free(bytecode);
        if (status == LUA_OK) {
            status = lua_pcall(_state, 0, 0, 0);
        }
        return Finish(status, top);
    }

    std::expected<void, String> LuauVm::CallGlobal(StringView name) {
        const int top = lua_gettop(_state);
        lua_pushlstring(_state, name.data(), name.size());
        lua_rawget(_state, LUA_GLOBALSINDEX);
        if (!lua_isfunction(_state, -1)) {
            lua_settop(_state, top);
            return std::unexpected(Format("there is no function '{}'", ShownName(name)));
        }
        return Finish(lua_pcall(_state, 0, 0, 0), top);
    }

    std::expected<void, String> LuauVm::SetGlobal(StringView name, ScriptHandle object) {
        if (auto type = _binding->Host().TypeOf(object); !type) {
            return std::unexpected(std::move(type.error().message));
        }
        // A script can freeze the globals, and a write outside a protected call would then panic
        if (lua_getreadonly(_state, LUA_GLOBALSINDEX) != 0) {
            return std::unexpected(Format("the globals are frozen: '{}' is not set", ShownName(name)));
        }
        lua_pushlstring(_state, name.data(), name.size());
        _binding->PushObject(_state, object);
        lua_rawset(_state, LUA_GLOBALSINDEX);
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
        LuauMemoryStats& stats = static_cast<LuauVm*>(vm)->_stats;
        void* grown = nullptr;
        if (newSize != 0) {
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
        return grown;
    }

    std::expected<void, String> LuauVm::Finish(int status, int top) {
        if (status == LUA_OK) {
            lua_settop(_state, top);
            return {};
        }
        String error;
        if (lua_type(_state, -1) == LUA_TSTRING) {
            size_t size = 0;
            const char* text = lua_tolstring(_state, -1, &size);
            error.assign(text, size);
        } else {
            error = Format("the error value is a {}", lua_typename(_state, lua_type(_state, -1)));
        }
        lua_settop(_state, top);
        return std::unexpected(std::move(error));
    }

}  // namespace BECore
