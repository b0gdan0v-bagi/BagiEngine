#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/Export/ExportOutput.h>
#include <Widgets/Export/ExportSigningKey.h>
#include <cstdint>
#include <expected>

namespace BECore {

    // An APK written, aligned and signed (APK Signature Scheme v2) with no tool of the SDK or the JDK; what a phone asks of it:
    // `tools/export/android/CLAUDE.md`. `tools/export/apk_file.py` does the same for the script, so the two change together;
    // `tools/export/tests/android_apk_cases.json` holds both to the same bytes

    /// One file of an APK
    struct ExportApkEntry {
        /// The path in the APK, with forward slashes
        String name;
        /// The content, when there is no @ref file
        Vector<uint8_t> bytes;
        /// The file that holds the content, read in pieces
        Path file;
    };

    /// The signature of the signed data of the block: `ExportSigningKey::Sign`, or a test's stand-in
    using ExportApkSigner = FunctionRef<std::expected<Vector<uint8_t>, String>(Span<const uint8_t> data)>;

    /**
     * @brief Makes @p apk of @p entries, in their order, signed by @p sign for the key of @p certificate.
     *
     * @p checkpoint is asked between the pieces and its error gives the export up. Whatever fails, no @p apk is left
     */
    [[nodiscard]] ExportOutcome WriteExportApk(const Path& apk, Span<const ExportApkEntry> entries, const ExportCertificate& certificate, ExportApkSigner sign,
                                               FunctionRef<ExportOutcome()> checkpoint);

}  // namespace BECore
