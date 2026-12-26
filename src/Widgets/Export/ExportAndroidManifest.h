#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Export/ExportAndroidProject.h>
#include <expected>

namespace BECore {

    // The binary manifest of an APK, rewritten with no aapt2: what a project's APK takes over the manifest the ready Android player was linked with.
    // `tools/export/android_manifest.py` does the same for the script byte for byte, so the two change together;
    // `tools/export/tests/android_manifest_cases.json` holds both to the same files

    struct ExportManifestAttribute {
        Optional<String> namespaceUri;
        String name;
        /// None for a name the system knows by its text
        Optional<uint32_t> resourceId;
        /// The type of the typed value (frameworks/base `Res_value`)
        uint8_t type = 0;
        /// The value of every type but a string
        uint32_t data = 0;
        /// The value of a string
        String text;
        /// The text the manifest had; none where aapt2 keeps only the value
        Optional<String> raw;
    };

    struct ExportManifestElement {
        String name;
        uint32_t line = 0;
        uint32_t endLine = 0;
        Optional<String> namespaceUri;
        Optional<String> comment;
        Vector<ExportManifestAttribute> attributes;
        Vector<ExportManifestElement> children;
    };

    struct ExportManifestNamespace {
        String prefix;
        String uri;
        uint32_t line = 0;
    };

    struct ExportAndroidManifest {
        /// The encoding of the string pool
        bool utf8 = false;
        Vector<ExportManifestNamespace> namespaces;
        ExportManifestElement root;
    };

    /**
     * @brief The model of the binary manifest @p bytes; an error sentence for bytes that are none or hold what aapt2 does not write for a manifest.
     *
     * Every offset of the file is checked, so a damaged one is an error and never a read outside @p bytes
     */
    [[nodiscard]] std::expected<ExportAndroidManifest, String> ReadExportAndroidManifest(Span<const uint8_t> bytes);

    /**
     * @brief The binary XML of @p manifest.
     *
     * Two things Android does not check and gets wrong without a word are kept: the names with a resource id come first in the string pool, in the order
     * of the resource map, and the attributes of an element are ordered by resource id, which the system searches them by
     */
    [[nodiscard]] std::expected<Vector<uint8_t>, String> WriteExportAndroidManifest(const ExportAndroidManifest& manifest);

    /**
     * @brief The manifest @p player of the Android player as the manifest of the APK of @p settings, as ReadExportAndroidSettings gave them.
     *
     * The label becomes the text itself in place of the player's string resource; the package of the resource table stays, as
     * `aapt2 --rename-manifest-package` leaves it. An error sentence for a manifest without what is rewritten, and for a permission or
     * feature of the settings that @p player declares itself
     */
    [[nodiscard]] std::expected<Vector<uint8_t>, String> RewriteExportAndroidManifest(Span<const uint8_t> player, const ExportAndroidSettings& settings);

}  // namespace BECore
