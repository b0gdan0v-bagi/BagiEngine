#pragma once

struct lua_State;

namespace BECore {

    /// Replaces the library's `print`, `setfenv` and the functions whose work a script could make endless; before `SandboxLuauState`
    void InstallBoundedLuauLibrary(lua_State* state);

    /// Freezes the globals, the libraries and the string metatable; scripts write their globals into a table that reads them
    void SandboxLuauState(lua_State* state);

}  // namespace BECore
