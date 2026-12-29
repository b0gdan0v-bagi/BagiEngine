#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// The orders of "My GPU machine" on disk, so that a closed editor loses none. Main thread only
namespace BECore {

    /// In the editor's user folder, one for every project of this person
    inline constexpr StringView kArtGenGpuOrdersFile = "artgen-gpu-orders.json";

    /// A larger file is moved aside without being read. An order not sent yet is kept with its text, up to kMaxArtGenSourceOrderBytes, and
    /// several projects may each hold one
    inline constexpr size_t kMaxArtGenGpuOrdersFileBytes = 16 * 1024 * 1024;

    /// The projects the file remembers; over it the longest unchanged one with no open order goes first
    inline constexpr size_t kMaxArtGenGpuProjects = 32;

    CORE_ENUM(ArtGenGpuEnd, uint8_t, Open, Done, Failed, Canceled)

    /// A file of an order that was taken: its place follows from the order's id and its name
    struct ArtGenGpuSavedFile {
        /// IsArtGenGpuFileName()
        String name;
        int64_t seed = 0;
    };

    struct ArtGenGpuSavedOrder {
        /// The editor's own name of the order, which makes a second `POST` of it harmless
        String key;
        /// The server it was made for: an id means nothing to another one
        String url;
        /// Empty until the server answered the `POST`
        String id;
        String app;
        String preset;
        int32_t count = 1;
        /// The order text, kept while there is no id
        String order;
        /// A `POST` left this computer, so the server may have the order
        bool sent = false;
        bool cancelRequested = false;
        ArtGenGpuEnd end = ArtGenGpuEnd::Open;
        /// Why it failed, or what the person should know of how it ended
        String error;
        Vector<ArtGenGpuSavedFile> files;
        /// The compact text of one object of the caller's own, given back with the order; empty: none
        String context;
    };

    /// What one project has: the order on its way and the last one that ended
    struct ArtGenGpuProjectOrders {
        Optional<ArtGenGpuSavedOrder> open;
        Optional<ArtGenGpuSavedOrder> last;
    };

    struct ArtGenGpuOrdersLoad {
        ArtGenGpuProjectOrders orders;
        /// A sentence for the person when something of the file was not usable
        String notice;
    };

    /**
     * @brief The orders of the project at @p root; none when there is no folder or no file
     *
     * A file that does not parse, is too big or comes from a newer editor is moved aside (MoveUserFileAside); one with an order that
     * cannot be used is copied (KeepUserFileCopy) and the rest is read. The error says the file cannot be used now: it was not touched, must not
     * be written, and is no file with no orders.
     */
    [[nodiscard]] std::expected<ArtGenGpuOrdersLoad, String> LoadArtGenGpuOrders(const Path& userDirectory, StringView root);

    /// Puts the orders of @p root into the file and leaves those of every other project as they are, so that two editors of two projects do
    /// not lose each other's. Readable by the user alone. Refused when the file cannot be read now. The value is a sentence for the person when
    /// the file found was moved aside first, else empty
    [[nodiscard]] std::expected<String, String> SaveArtGenGpuOrders(const Path& userDirectory, StringView root, const ArtGenGpuProjectOrders& orders);

}  // namespace BECore
