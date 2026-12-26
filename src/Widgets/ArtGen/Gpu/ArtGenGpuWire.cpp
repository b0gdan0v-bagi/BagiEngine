#include "ArtGenGpuWire.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/Todo/TodoStoreJson.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr size_t kSha256HexLength = 64;
        constexpr size_t kNumberedDeviceLength = 4;  // "com1"
        constexpr size_t kDevicePortLength = 3;
        constexpr int64_t kMaxPercent = 100;

        bool IsIdCharacter(char symbol) {
            return AsciiText::IsAlpha(symbol) || AsciiText::IsDigit(symbol) || symbol == '_' || symbol == '-';
        }

        bool IsFileNameCharacter(char symbol) {
            return IsIdCharacter(symbol) || symbol == ' ' || symbol == '.' || symbol == '(' || symbol == ')' || symbol == '+';
        }

        /// A string member cut at a character boundary; empty when it is missing or of another type
        String ReadCut(JsonView object, StringView key, size_t limit) {
            const Optional<JsonView> found = FindParam(object, key);
            String text;
            if (!found || !found->IsString() || !found->ReadText(text)) {
                return {};
            }
            return String(CutTodoText(text, limit));
        }

        /// ReadCut() for a text a person reads: one line, a control character a blank
        String ReadNote(JsonView object) {
            String note = ReadCut(object, "note", kMaxArtGenGpuNoteBytes);
            for (char& symbol : note) {
                if (static_cast<unsigned char>(symbol) < ' ' || symbol == '\x7F') {
                    symbol = ' ';
                }
            }
            return String(AsciiText::Trim(note, " "));
        }

        /// A string member IsArtGenGpuId() takes: an id is never cut, a cut one would name another order
        Optional<String> ReadId(JsonView object) {
            Optional<String> id = GetParamString(object, "id");
            if (!id || !IsArtGenGpuId(*id)) {
                return std::nullopt;
            }
            return id;
        }

        ArtGenGpuOrderState ReadState(JsonView object) {
            const String word = ReadCut(object, "state", kMaxArtGenGpuIdBytes);
            if (word == "running") {
                return ArtGenGpuOrderState::Running;
            }
            if (word == "done") {
                return ArtGenGpuOrderState::Done;
            }
            if (word == "failed") {
                return ArtGenGpuOrderState::Failed;
            }
            if (word == "canceled") {
                return ArtGenGpuOrderState::Canceled;
            }
            // `queued`, and a state a newer server has: the order is still waiting
            return ArtGenGpuOrderState::Queued;
        }

        ArtGenGpuMachine ReadMachine(JsonView object) {
            const String word = ReadCut(object, "state", kMaxArtGenGpuIdBytes);
            if (word == "online") {
                return ArtGenGpuMachine::Online;
            }
            if (word == "busy") {
                return ArtGenGpuMachine::Busy;
            }
            if (word == "offline") {
                return ArtGenGpuMachine::Offline;
            }
            return ArtGenGpuMachine::Unknown;
        }

        /// Lower-case hex of a SHA-256, or nothing
        Optional<String> ReadSha256(JsonView object) {
            const Optional<String> text = GetParamString(object, "sha256");
            if (!text || text->size() != kSha256HexLength || !std::all_of(text->begin(), text->end(), AsciiText::IsHexDigit)) {
                return std::nullopt;
            }
            return AsciiText::ToLowerString(*text);
        }

        /// Absent, or a word this build does not know, is undecided
        ArtGenGpuChoice ReadChoice(JsonView object) {
            return ParseArtGenGpuChoice(StringView(ReadCut(object, "choice", kMaxArtGenGpuIdBytes))).value_or(ArtGenGpuChoice::None);
        }

        Optional<ArtGenGpuFile> ReadFile(JsonView row) {
            const Optional<int64_t> number = GetParamInt(row, "n");
            const Optional<int64_t> size = GetParamInt(row, "size");
            Optional<String> name = GetParamString(row, "name");
            Optional<String> digest = ReadSha256(row);
            if (!number || *number < 0 || *number > kMaxArtGenGpuFileNumber || !size || *size < 0 || static_cast<uint64_t>(*size) > kMaxArtGenGpuFileBytes || !name || !IsArtGenGpuFileName(*name) ||
                !digest) {
                return std::nullopt;
            }
            ArtGenGpuFile file;
            file.n = static_cast<uint32_t>(*number);
            file.artifact = ReadCut(row, "artifact", kMaxArtGenGpuNameBytes);
            file.name = std::move(*name);
            file.size = static_cast<uint64_t>(*size);
            file.sha256 = std::move(*digest);
            file.choice = ReadChoice(row);
            // JSON cannot be cut, so a record over the cap is left out
            if (const Optional<JsonView> record = FindParam(row, "provenance"); record && record->IsObject() && record->Raw().size() <= kMaxArtGenGpuProvenanceBytes) {
                file.provenance = SortedTextOf(*record);
            }
            return file;
        }

        /// Two files of one number or one name (in any case, as a folder of macOS and Windows sees it) cannot both be fetched
        bool Repeats(const Vector<ArtGenGpuFile>& files, const ArtGenGpuFile& file) {
            return std::any_of(files.begin(), files.end(), [&](const ArtGenGpuFile& taken) { return taken.n == file.n || AsciiText::EqualsIgnoreCase(taken.name, file.name); });
        }

        void ReadFiles(JsonView object, ArtGenGpuOrder& order) {
            const Optional<JsonView> found = FindParam(object, "files");
            if (!found || !found->IsArray()) {
                return;
            }
            for (const JsonView row : found->Items()) {
                Optional<ArtGenGpuFile> file = order.files.size() < kMaxArtGenGpuFiles ? ReadFile(row) : std::nullopt;
                if (!file || Repeats(order.files, *file)) {
                    ++order.refusedFiles;
                    continue;
                }
                order.files.push_back(std::move(*file));
            }
            if (order.refusedFiles > 0) {
                LOG_WARNING("ArtGen GPU: {} files of an order are not taken (an unusable or repeated row, or past the cap)", order.refusedFiles);
            }
        }

        /// Tapes @p text into @p tape; the error, and every error of the readers, names nothing of the text
        std::expected<JsonView, String> ReadObject(JsonTape& tape, StringView text) {
            if (const auto parsed = tape.Parse(WithoutUtf8Bom(text)); !parsed) {
                return std::unexpected(Format("the server's answer is no JSON: {} at offset {}", parsed.error().message, parsed.error().offset));
            }
            const JsonView root(tape, 0);
            if (!root.IsObject()) {
                return std::unexpected(String("the server's answer is no JSON object"));
            }
            return root;
        }

    }  // namespace

    bool IsArtGenGpuId(StringView id) {
        return !id.empty() && id.size() <= kMaxArtGenGpuIdBytes && std::all_of(id.begin(), id.end(), IsIdCharacter);
    }

    bool IsArtGenGpuDeviceName(StringView name) {
        const StringView stem = AsciiText::Trim(name.substr(0, name.find('.')), " ");
        constexpr StringView kPlain[] = {"con", "prn", "aux", "nul"};
        for (const StringView device : kPlain) {
            if (AsciiText::EqualsIgnoreCase(stem, device)) {
                return true;
            }
        }
        if (stem.size() != kNumberedDeviceLength || !AsciiText::IsDigit(stem.back())) {
            return false;
        }
        const StringView port = stem.substr(0, kDevicePortLength);
        return AsciiText::EqualsIgnoreCase(port, "com") || AsciiText::EqualsIgnoreCase(port, "lpt");
    }

    bool IsArtGenGpuFileName(StringView name) {
        if (name.empty() || name.size() > kMaxArtGenGpuNameBytes || !std::all_of(name.begin(), name.end(), IsFileNameCharacter)) {
            return false;
        }
        // Windows drops a last dot or space, so such a name would land on another file
        if (name.front() == '.' || name.front() == ' ' || name.back() == '.' || name.back() == ' ') {
            return false;
        }
        return name.find("..") == StringView::npos && !IsArtGenGpuDeviceName(name);
    }

    StringView ArtGenGpuChoiceWord(ArtGenGpuChoice choice) {
        switch (choice) {
            case ArtGenGpuChoice::Chosen:
                return "chosen";
            case ArtGenGpuChoice::Rejected:
                return "rejected";
            case ArtGenGpuChoice::None:
                break;
        }
        return "none";
    }

    Optional<ArtGenGpuChoice> ParseArtGenGpuChoice(StringView word) {
        for (const ArtGenGpuChoice choice : {ArtGenGpuChoice::None, ArtGenGpuChoice::Chosen, ArtGenGpuChoice::Rejected}) {
            if (word == ArtGenGpuChoiceWord(choice)) {
                return choice;
            }
        }
        return std::nullopt;
    }

    String ArtGenGpuOrderPath(StringView id) {
        return Format("{}/{}", kArtGenGpuOrdersPath, id);
    }

    String ArtGenGpuChoicePath(StringView id) {
        return Format("{}/{}/choice", kArtGenGpuOrdersPath, id);
    }

    String ArtGenGpuCancelPath(StringView id) {
        return Format("{}/{}/cancel", kArtGenGpuOrdersPath, id);
    }

    String ArtGenGpuFilePath(StringView id, uint32_t n) {
        return Format("{}/{}/files/{}", kArtGenGpuOrdersPath, id, n);
    }

    String WriteArtGenGpuNewOrder(const ArtGenGpuNewOrder& order) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Member("app", StringView(order.app));
        writer.Member("count", order.count);
        writer.Member("key", StringView(order.key));
        writer.Member("order", StringView(order.order));
        writer.Member("preset", StringView(order.preset));
        writer.EndObject();
        return text;
    }

    String WriteArtGenGpuChoices(const Vector<ArtGenGpuFileChoice>& files) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Key("files");
        writer.BeginObject();
        for (const ArtGenGpuFileChoice& file : files) {
            writer.Member(StringView(Format("{}", file.n)), ArtGenGpuChoiceWord(file.choice));
        }
        writer.EndObject();
        writer.EndObject();
        return text;
    }

    std::expected<ArtGenGpuStatus, String> ReadArtGenGpuStatus(StringView text) {
        JsonTape tape;
        const auto root = ReadObject(tape, text);
        if (!root) {
            return std::unexpected(root.error());
        }
        const Optional<JsonView> machine = FindParam(*root, "machine");
        if (!machine || !machine->IsObject()) {
            return std::unexpected(String("the server's answer is no status of a machine"));
        }
        ArtGenGpuStatus status;
        status.machine = ReadMachine(*machine);
        status.note = ReadNote(*machine);
        if (const Optional<JsonView> presets = FindParam(*root, "presets"); presets && presets->IsArray()) {
            for (const JsonView item : presets->Items()) {
                if (status.presets.size() >= kMaxArtGenGpuPresets) {
                    break;
                }
                String name;
                if (item.IsString() && item.ReadText(name) && !name.empty()) {
                    status.presets.emplace_back(CutTodoText(name, kMaxArtGenGpuNameBytes));
                }
            }
        }
        return status;
    }

    std::expected<String, String> ReadArtGenGpuOrderId(StringView text) {
        JsonTape tape;
        const auto root = ReadObject(tape, text);
        if (!root) {
            return std::unexpected(root.error());
        }
        Optional<String> id = ReadId(*root);
        if (!id) {
            return std::unexpected(String("the server's answer names no order id"));
        }
        return std::move(*id);
    }

    std::expected<Vector<ArtGenGpuOrderRow>, String> ReadArtGenGpuOrders(StringView text) {
        JsonTape tape;
        const auto root = ReadObject(tape, text);
        if (!root) {
            return std::unexpected(root.error());
        }
        const Optional<JsonView> list = FindParam(*root, "orders");
        if (!list || !list->IsArray()) {
            return std::unexpected(String("the server's answer is no list of orders"));
        }
        Vector<ArtGenGpuOrderRow> rows;
        size_t dropped = 0;
        for (const JsonView item : list->Items()) {
            Optional<String> id = ReadId(item);
            if (!id || rows.size() >= kMaxArtGenGpuOrders) {
                ++dropped;
                continue;
            }
            ArtGenGpuOrderRow row;
            row.id = std::move(*id);
            row.key = ReadCut(item, "key", kMaxArtGenGpuIdBytes);
            row.app = ReadCut(item, "app", kMaxArtGenGpuNameBytes);
            row.state = ReadState(item);
            rows.push_back(std::move(row));
        }
        if (dropped > 0) {
            LOG_WARNING("ArtGen GPU: {} rows of the list of orders are not taken (no usable id, or past the cap)", dropped);
        }
        return rows;
    }

    std::expected<ArtGenGpuOrder, String> ReadArtGenGpuOrder(StringView text) {
        JsonTape tape;
        const auto root = ReadObject(tape, text);
        if (!root) {
            return std::unexpected(root.error());
        }
        Optional<String> id = ReadId(*root);
        if (!id) {
            return std::unexpected(String("the server's answer names no order id"));
        }
        ArtGenGpuOrder order;
        order.id = std::move(*id);
        order.state = ReadState(*root);
        order.note = ReadNote(*root);
        if (const Optional<int64_t> ahead = GetParamInt(*root, "ahead"); ahead && *ahead >= 0) {
            order.ahead = static_cast<int32_t>(std::min<int64_t>(*ahead, std::numeric_limits<int32_t>::max()));
        }
        if (const Optional<int64_t> percent = GetParamInt(*root, "percent")) {
            order.percent = static_cast<int32_t>(std::clamp<int64_t>(*percent, 0, kMaxPercent));
        }
        ReadFiles(*root, order);
        return order;
    }

    String ReadArtGenGpuRefusal(StringView text) {
        return ParseTodoRefusal(text);
    }

}  // namespace BECore
