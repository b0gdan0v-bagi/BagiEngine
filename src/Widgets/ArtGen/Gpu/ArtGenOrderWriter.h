#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/Reference/ArtGenReference.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// The order text of a project (`tools/artgen/ci/order/CLAUDE.md`), what `artgen_order_write.py` writes, written by the editor
namespace BECore {

    class ArtGenOrderPictureCache;

    /// The line that makes a text an order; its number is the format's version
    inline constexpr StringView kArtGenOrderMarker = "artgen-order: 1";
    /// `MAX_ORDER_BYTES` of the Python writer: the CI hands on a little more of an entry, its title among it
    inline constexpr size_t kMaxArtGenOrderBytes = 60 * 1024;
    /// Of an order with a `source` reference, the picture a model is made from: it goes to the server alone, whose limit this is, never
    /// through an entry of the CI
    inline constexpr size_t kMaxArtGenSourceOrderBytes = 1024 * 1024;
    inline constexpr size_t kMaxArtGenOrderFiles = 64;

    /// An object an order makes: one without a name is the order's only subject
    struct ArtGenOrderItem {
        String name;
        String text;
        String preset;  // empty: the order's
    };

    struct ArtGenOrderRequest {
        Path appRoot;
        /// The engine's art generation folder, the one that holds its `presets/` and `workflows/`
        Path engineRoot;
        /// The name of the project; empty: the name of its folder, made to fit
        String app;
        String preset;
        /// The preset object of an unsaved preset, ordered under `preset` made a valid name; empty: the preset is read by its name
        String draft;
        Vector<ArtGenOrderItem> items;
        /// The first seed of the run; none: the machine draws one
        Optional<int64_t> seed;
        /// The run's own reference, which replaces that of every preset of the order
        Optional<ArtGenReference> reference;
        /// What earlier orders learnt of the pictures; null: nothing is remembered
        ArtGenOrderPictureCache* pictureCache = nullptr;
    };

    /// The name an order gives the project of @p appRoot when the request names none; the server is told the same one
    [[nodiscard]] String ArtGenOrderAppName(const Path& appRoot);

    /// The name an order carries an unsaved preset under: @p name made a valid preset name
    [[nodiscard]] String ArtGenOrderPresetName(StringView name);

    /**
     * @brief The order of @p request: the presets, workflows and pictures the run reads from the project and the machine does not have
     *
     * Every file of the project is followed through its links and one that leads out of the project is not read: what an order carries
     * leaves this computer. A text over its limit (kMaxArtGenOrderBytes, or kMaxArtGenSourceOrderBytes with a `source` reference) has its
     * pictures halved until it fits. A `source` reference fits a preset of models alone, any other mode one of images. The error is a
     * sentence for the person.
     */
    [[nodiscard]] std::expected<String, String> WriteArtGenOrder(const ArtGenOrderRequest& request);

}  // namespace BECore
