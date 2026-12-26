#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// The bodies and the answers of the server's API behind "My GPU machine" (`src/Widgets/ArtGen/Gpu/CLAUDE.md` holds the contract and the
/// reading rules). Pure: no socket, no file. An answer is a stranger's text, so every reader is bounded and its error is a sentence that
/// quotes nothing of the answer.
namespace BECore {

    inline constexpr StringView kArtGenGpuStatusPath = "/api/art/v1/status";
    inline constexpr StringView kArtGenGpuOrdersPath = "/api/art/v1/orders";

    /// The body of `POST /orders/{id}/cancel`
    inline constexpr StringView kArtGenGpuCancelBody = "{}";

    inline constexpr size_t kMaxArtGenGpuPresets = 64;
    inline constexpr size_t kMaxArtGenGpuOrders = 256;
    inline constexpr size_t kMaxArtGenGpuFiles = 128;
    inline constexpr uint64_t kMaxArtGenGpuFileBytes = 64 * 1024 * 1024;
    /// The largest number a file of an order may have
    inline constexpr uint32_t kMaxArtGenGpuFileNumber = 100000;
    inline constexpr size_t kMaxArtGenGpuIdBytes = 64;
    inline constexpr size_t kMaxArtGenGpuNameBytes = 128;
    /// A note of the machine or of an order
    inline constexpr size_t kMaxArtGenGpuNoteBytes = 300;
    inline constexpr size_t kMaxArtGenGpuProvenanceBytes = 16 * 1024;

    /// What the server says of the machine; Unknown is a word this build does not know, which forbids nothing
    CORE_ENUM(ArtGenGpuMachine, uint8_t, Unknown, Online, Busy, Offline)

    CORE_ENUM(ArtGenGpuOrderState, uint8_t, Queued, Running, Done, Failed, Canceled)

    /// What a person says of a file of an order; None is undecided
    CORE_ENUM(ArtGenGpuChoice, uint8_t, None, Chosen, Rejected)

    struct ArtGenGpuStatus {
        ArtGenGpuMachine machine = ArtGenGpuMachine::Unknown;
        String note;
        Vector<String> presets;
    };

    /// What `POST /orders` sends
    struct ArtGenGpuNewOrder {
        /// The editor's own name of the order: the server answers the same id to the same key
        String key;
        String app;
        String preset;
        int32_t count = 1;
        /// The order text (`tools/artgen/ci/order/CLAUDE.md`)
        String order;
    };

    /// A row of `GET /orders`
    struct ArtGenGpuOrderRow {
        String id;
        String key;
        String app;
        ArtGenGpuOrderState state = ArtGenGpuOrderState::Queued;
    };

    struct ArtGenGpuFile {
        /// Its number in `GET /orders/{id}/files/{n}`
        uint32_t n = 0;
        /// `art` or `models`
        String artifact;
        /// A plain file name (IsArtGenGpuFileName())
        String name;
        uint64_t size = 0;
        /// Lower-case hex
        String sha256;
        /// The `.artgen.json` record as compact text with sorted keys; empty when there is none or it is over the cap
        String provenance;
        ArtGenGpuChoice choice = ArtGenGpuChoice::None;
    };

    /// One file of `POST /orders/{id}/choice`
    struct ArtGenGpuFileChoice {
        uint32_t n = 0;
        ArtGenGpuChoice choice = ArtGenGpuChoice::None;
    };

    struct ArtGenGpuOrder {
        String id;
        ArtGenGpuOrderState state = ArtGenGpuOrderState::Queued;
        /// Orders before this one in the queue
        Optional<int32_t> ahead;
        /// 0..100
        Optional<int32_t> percent;
        String note;
        Vector<ArtGenGpuFile> files;
        /// Rows of `files` that were not taken: an unusable or repeated one, and every one past the cap
        uint32_t refusedFiles = 0;
    };

    /// 1 to kMaxArtGenGpuIdBytes of `A-Z a-z 0-9 _ -`: an id of an order goes into a path of a request and names a folder
    [[nodiscard]] bool IsArtGenGpuId(StringView id);

    /// Whether Windows opens a file or folder of this name as a device, whatever its extension
    [[nodiscard]] bool IsArtGenGpuDeviceName(StringView name);

    /**
     * @brief Whether @p name can be written into a folder of the project on every system: one plain name, so no separator, drive or `..`,
     * of ASCII letters, digits, `_ - . ( ) +` and inner spaces, not starting with a dot, and no Windows device
     */
    [[nodiscard]] bool IsArtGenGpuFileName(StringView name);

    /// `chosen`, `rejected` or `none`, as the API and `inbox.json` write a choice
    [[nodiscard]] StringView ArtGenGpuChoiceWord(ArtGenGpuChoice choice);
    /// None for another word than the three of ArtGenGpuChoiceWord()
    [[nodiscard]] Optional<ArtGenGpuChoice> ParseArtGenGpuChoice(StringView word);

    /// The path of an order, of its cancel, of its choice and of one of its files; @p id is one IsArtGenGpuId() takes
    [[nodiscard]] String ArtGenGpuOrderPath(StringView id);
    [[nodiscard]] String ArtGenGpuChoicePath(StringView id);
    [[nodiscard]] String ArtGenGpuCancelPath(StringView id);
    [[nodiscard]] String ArtGenGpuFilePath(StringView id, uint32_t n);

    [[nodiscard]] String WriteArtGenGpuNewOrder(const ArtGenGpuNewOrder& order);

    /// The body of `POST /orders/{id}/choice`: only the files of @p files change
    [[nodiscard]] String WriteArtGenGpuChoices(const Vector<ArtGenGpuFileChoice>& files);

    [[nodiscard]] std::expected<ArtGenGpuStatus, String> ReadArtGenGpuStatus(StringView text);

    /// The id the server answers to `POST /orders`
    [[nodiscard]] std::expected<String, String> ReadArtGenGpuOrderId(StringView text);

    [[nodiscard]] std::expected<Vector<ArtGenGpuOrderRow>, String> ReadArtGenGpuOrders(StringView text);

    [[nodiscard]] std::expected<ArtGenGpuOrder, String> ReadArtGenGpuOrder(StringView text);

    /// The `detail` of an error answer as one printable line; empty when the body holds none (an HTML page of a proxy, say), so the caller
    /// names the HTTP status instead
    [[nodiscard]] String ReadArtGenGpuRefusal(StringView text);

}  // namespace BECore
