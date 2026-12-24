#include "LuauSandbox.h"

#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauLimits.h>
#include <lua.h>
#include <lualib.h>

namespace BECore {

    namespace {

        /// The bytes of a UTF-8 text that go on a character: their two highest bits
        constexpr unsigned char kUtf8ContinuationMask = 0xC0;
        constexpr unsigned char kUtf8Continuation = 0x80;

        // The functions below are plain `lua_CFunction`s with no C++ object that a longjmp could skip (CLAUDE.md)

        /// Where a text of @p size bytes is cut to keep at most @p room of them and no half of a character
        size_t CutLength(const char* text, size_t size, size_t room) {
            if (size <= room) {
                return size;
            }
            while (room > 0 && (static_cast<unsigned char>(text[room]) & kUtf8ContinuationMask) == kUtf8Continuation) {
                --room;
            }
            return room;
        }

        /// The arguments of a `print` or `warn` call as Luau's own `print` writes them, cut at what a log line takes. False when the frame
        /// has spent the lines both of them share
        bool ReadPrintLine(lua_State* state, char (&line)[kMaxPrintLineBytes], size_t& length) {
            auto* const binding = static_cast<LuauBinding*>(lua_callbacks(state)->userdata);
            const LuauPrint slot = binding->Guard().TakePrintLine();
            if (slot != LuauPrint::Write) {
                if (slot == LuauPrint::Notice) {
                    LOG_WARNING("print and warn: more than {} lines in a frame, the rest of them are dropped", kMaxPrintLinesPerFrame);
                }
                return false;
            }

            const int count = lua_gettop(state);
            length = 0;
            bool cut = false;
            for (int i = 1; !cut && i <= count; ++i) {
                if (i > 1 && length < kMaxPrintLineBytes) {
                    line[length++] = '\t';
                }
                size_t size = 0;
                const char* text = luaL_tolstring(state, i, &size);
                const size_t taken = CutLength(text, size, kMaxPrintLineBytes - length);
                std::memcpy(line + length, text, taken);
                length += taken;
                cut = taken < size;
                lua_pop(state, 1);
            }
            return true;
        }

        int Print(lua_State* state) {
            char line[kMaxPrintLineBytes];
            size_t length = 0;
            if (ReadPrintLine(state, line, length)) {
                LOG_INFO("{}", StringView(line, length));
            }
            return 0;
        }

        /// A Warning line of the log, so it also stands in the answer of a control call (Control/ControlScriptErrors.h)
        int Warn(lua_State* state) {
            char line[kMaxPrintLineBytes];
            size_t length = 0;
            if (ReadPrintLine(state, line, length)) {
                LOG_WARNING("{}", StringView(line, length));
            }
            return 0;
        }

        /// Refuses a native comparison of @p textLength by @p needleLength bytes that would take too long, with no safepoint to stop it
        void CheckSearchWork(lua_State* state, size_t textLength, size_t needleLength) {
            if (static_cast<uint64_t>(textLength) * static_cast<uint64_t>(needleLength) > kMaxSearchWork) {
                luaL_error(state, "too much to search: %llu bytes by %llu bytes", static_cast<unsigned long long>(textLength), static_cast<unsigned long long>(needleLength));
            }
        }

        /// The library function that the upvalue of a replacement holds; it needs no upvalue of its own, so it runs in this frame
        int CallOriginal(lua_State* state) {
            return lua_tocfunction(state, lua_upvalueindex(1))(state);
        }

        /// `string.find`, `match`, `gmatch` and `split`: the text and what is searched in it
        int Search(lua_State* state) {
            size_t textLength = 0;
            size_t needleLength = 0;
            luaL_checklstring(state, 1, &textLength);
            // Missing for `split`, whose separator then is one character; the others refuse that themselves
            luaL_optlstring(state, 2, "", &needleLength);
            CheckSearchWork(state, textLength, std::max<size_t>(needleLength, 1));
            return CallOriginal(state);
        }

        /// `string.gsub`: a replacement text with `%` in it is read again at each match, and an empty match adds nothing to what is made
        int Substitute(lua_State* state) {
            size_t textLength = 0;
            size_t needleLength = 0;
            luaL_checklstring(state, 1, &textLength);
            luaL_optlstring(state, 2, "", &needleLength);
            if (lua_type(state, 3) == LUA_TSTRING) {
                size_t length = 0;
                const char* replacement = lua_tolstring(state, 3, &length);
                if (std::memchr(replacement, '%', length) != nullptr) {
                    needleLength = std::max(needleLength, length);
                }
            }
            CheckSearchWork(state, textLength, std::max<size_t>(needleLength, 1));
            return CallOriginal(state);
        }

        /// A function the library calls for each element has to be a script's: a library function has no safepoint of its own
        void CheckScriptFunction(lua_State* state, int index) {
            luaL_checktype(state, index, LUA_TFUNCTION);
            luaL_argcheck(state, lua_iscfunction(state, index) == 0, index, "a function of the script, not of the library");
        }

        /// `table.foreach` and `table.foreachi`
        int ForEach(lua_State* state) {
            CheckScriptFunction(state, 2);
            return CallOriginal(state);
        }

        /// `table.sort`: without a comparator it compares strings natively
        int Sort(lua_State* state) {
            luaL_checktype(state, 1, LUA_TTABLE);
            if (!lua_isnoneornil(state, 2)) {
                CheckScriptFunction(state, 2);
                return CallOriginal(state);
            }
            const int count = lua_objlen(state, 1);
            size_t longest = 0;
            for (int i = 1; i <= count; ++i) {
                if (lua_rawgeti(state, 1, i) == LUA_TSTRING) {
                    longest = std::max<size_t>(longest, static_cast<size_t>(lua_objlen(state, -1)));
                }
                lua_pop(state, 1);
            }
            CheckSearchWork(state, static_cast<size_t>(count), longest);
            return CallOriginal(state);
        }

        /// `setfenv`: level 0 replaces the globals of the thread, which every chunk loaded later takes as its own
        int SetEnvironment(lua_State* state) {
            // Told as the library tells it: a numeric string is a level too
            const bool replacesGlobals = lua_isnumber(state, 1) != 0 && lua_tonumber(state, 1) == 0;
            luaL_argcheck(state, !replacesGlobals, 1, "level 0 would replace the globals of every script");
            return CallOriginal(state);
        }

        /// Puts @p bounded over the function @p name of the library table @p library, with the function as its upvalue
        void Bound(lua_State* state, const char* library, const char* name, lua_CFunction bounded) {
            lua_getglobal(state, library);
            lua_getfield(state, -1, name);
            lua_pushcclosure(state, bounded, name, 1);
            lua_setfield(state, -2, name);
            lua_pop(state, 1);
        }

    }  // namespace

    void InstallBoundedLuauLibrary(lua_State* state) {
        lua_pushcfunction(state, &Print, "print");
        lua_setglobal(state, "print");
        lua_pushcfunction(state, &Warn, "warn");
        lua_setglobal(state, "warn");
        lua_getglobal(state, "setfenv");
        lua_pushcclosure(state, &SetEnvironment, "setfenv", 1);
        lua_setglobal(state, "setfenv");
        Bound(state, "string", "find", &Search);
        Bound(state, "string", "match", &Search);
        Bound(state, "string", "gmatch", &Search);
        Bound(state, "string", "split", &Search);
        Bound(state, "string", "gsub", &Substitute);
        Bound(state, "table", "sort", &Sort);
        Bound(state, "table", "foreach", &ForEach);
        Bound(state, "table", "foreachi", &ForEach);
    }

    void SandboxLuauState(lua_State* state) {
        luaL_sandbox(state);
        luaL_sandboxthread(state);
        // Off again: an import resolved when a chunk loads keeps the value a global had then, and the chunks of a VM share their globals
        lua_setsafeenv(state, LUA_GLOBALSINDEX, false);
    }

}  // namespace BECore
