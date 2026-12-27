#pragma once

#include <BECore/Types/Types.h>

/// The page's share of the crash reports (web/shell.html, window.bagiWebCrash): a crashed module can write nothing, so the page's script
/// keeps what failed and a later load reads it. Outside a page every call does nothing. Main thread only.
namespace BECore::Detail {

    /// From now on the page keeps its failures, in later loads too. @p runHeader, report lines about this run, goes into the reports of this load
    void ArmPageCrashes(StringView runHeader);

    /// The page keeps nothing any more and forgets what it has kept
    void DisarmPageCrashes();

    /// The failures of this load are not kept; what earlier loads kept stays
    void MutePageCrashes();

    /// The oldest kept report, a text of TelemetryCrashFormat
    [[nodiscard]] Optional<String> OldestPageCrash();

    /// False when the page could not remove it
    [[nodiscard]] bool RemoveOldestPageCrash();

}  // namespace BECore::Detail
