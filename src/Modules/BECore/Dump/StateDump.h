#pragma once

#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    /// The format of a dump file. Raised when the envelope or the meaning of a part changes; a reader takes this one alone
    inline constexpr uint32_t kStateDumpVersion = 1;

    /// A dump is bounded as a save is: a larger file is refused before it is allocated, and is not written
    inline constexpr size_t kMaxStateDumpBytes = ReaderLimits::kMaxBinaryStreamBytes;

    /// Elements open at once in the XML of a dump, the root included
    inline constexpr size_t kMaxStateDumpXmlDepth = ReaderLimits::kMaxXmlNesting;

    /// `<node>` elements open at once: the reader of a node recurses once per level, two entries of kMaxStateDumpXmlDepth each
    inline constexpr size_t kMaxStateDumpNodeDepth = 100;

    /// Every dump file is named so, which keeps a dump from being written over another file
    inline constexpr StringView kStateDumpExtension = ".state.xml";

    /// The part of the body that holds the scenes (Dump/SceneDump.h)
    inline constexpr const char* kStateDumpScenesPart = "scenes";

    /// The parts of the run that no node holds (Dump/RunDump.h)
    inline constexpr const char* kStateDumpClockPart = "clock";
    inline constexpr const char* kStateDumpVarsPart = "uiVars";
    inline constexpr const char* kStateDumpWindowsPart = "uiWindows";

    /// What the app holds outside its nodes (IApp::SaveRunState()), absent for an app without the hook
    inline constexpr const char* kStateDumpAppPart = "app";

    CORE_ENUM(StateDumpErrorKind, uint8_t,
              VersionMismatch,  ///< another format, engine version, content version or app
              Invalid,          ///< not a dump, or one that says something this build cannot take whole
              Disk)             ///< the file cannot be read or written

    struct StateDumpError {
        StateDumpErrorKind kind = StateDumpErrorKind::Invalid;
        String detail;  ///< one sentence, never empty
    };

    /// What a reader or a writer of a dump answers with when it takes nothing
    [[nodiscard]] inline std::unexpected<StateDumpError> RefuseStateDump(String detail, StateDumpErrorKind kind = StateDumpErrorKind::Invalid) {
        return std::unexpected(StateDumpError{kind, eastl::move(detail)});
    }

    /// One thing a dump does not hold
    struct StateDumpUnsaved {
        String what;
        String why;
    };

    /**
     * @brief A dump of a running app as data: what `Dump/StateDumpFile.h` writes and reads
     *
     * Move-only.
     */
    struct StateDump {
        String app;
        Vector<StateDumpUnsaved> unsaved;
        /// The parts of the state, one child element each; which parts there are is the reader's list (StateDumpFile.cpp)
        pugi::xml_document body;
    };

}  // namespace BECore
