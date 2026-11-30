#pragma once

#include <BECore/Memory/ArenaStats.h>
#include <BECore/Memory/PoolStats.h>

namespace BECore::Tests {

    /// A row of the arena registry for the length of a scope, with no arena behind it: a view of the registry has at least this one
    class RegisteredArena {
    public:
        explicit RegisteredArena(const char* name) : _slot(ArenaStatsSlot::Claim(name)) {}
        ~RegisteredArena() {
            _slot.Release();
        }
        RegisteredArena(const RegisteredArena&) = delete;
        RegisteredArena& operator=(const RegisteredArena&) = delete;

    private:
        ArenaStatsSlot _slot;
    };

    /// RegisteredArena for the pool registry
    class RegisteredPool {
    public:
        explicit RegisteredPool(const char* name) : _slot(PoolStatsSlot::Claim(name, sizeof(uint64_t), false)) {}
        ~RegisteredPool() {
            _slot.Release();
        }
        RegisteredPool(const RegisteredPool&) = delete;
        RegisteredPool& operator=(const RegisteredPool&) = delete;

    private:
        PoolStatsSlot _slot;
    };

}  // namespace BECore::Tests
