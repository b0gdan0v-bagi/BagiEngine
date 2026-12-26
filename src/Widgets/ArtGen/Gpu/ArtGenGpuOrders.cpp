#include "ArtGenGpuOrders.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>

namespace BECore {

    namespace {

        constexpr int kWriteIndent = 2;
        constexpr int64_t kOrdersVersion = 1;
        constexpr StringView kBadSuffix = ".bad";

        /// The file as it was read; `tape` borrows `text`, so the two stay together
        struct Document {
            String text;
            JsonTape tape;
            /// The list of projects can be read from `tape`
            bool usable = false;
            String notice;
        };

        Path BadFileOf(const Path& file) {
            return Path(Format("{}{}", file.View(), kBadSuffix));
        }

        /// The whole file is of no use: it goes to `.bad`, so nothing overwrites it, and the list starts empty
        std::expected<void, String> MoveAside(const Path& file, StringView why, Document& document) {
            const Path target = BadFileOf(file);
            if (const auto moved = RenameFile(file.View(), target.View()); !moved) {
                return std::unexpected(Format("{} {} and could not be put aside, so it is left as it is: {}", kArtGenGpuOrdersFile, why, moved.error()));
            }
            LOG_WARNING("ArtGen GPU: {} {}; kept as '{}'", kArtGenGpuOrdersFile, why, target.View());
            document.notice = Format("{} {}; it was kept as {} and the list of orders starts empty", kArtGenGpuOrdersFile, why, PathFilename(target.View()));
            return {};
        }

        std::expected<void, String> ReadDocument(const Path& userDirectory, Document& document) {
            if (userDirectory.Empty()) {
                return {};
            }
            const Path file = userDirectory / kArtGenGpuOrdersFile;
            const Optional<FileInfo> info = GetFileInfo(file.View());
            if (!info) {
                return {};
            }
            if (info->size > kMaxArtGenGpuOrdersFileBytes) {
                return MoveAside(file, "is too big", document);
            }
            auto text = ReadTextFile(file.View(), kMaxArtGenGpuOrdersFileBytes);
            if (!text) {
                return std::unexpected(Format("{} cannot be read, so it is left as it is", kArtGenGpuOrdersFile));
            }
            document.text = std::move(*text);
            if (!document.tape.Parse(WithoutUtf8Bom(document.text)) || !JsonView(document.tape, 0).IsObject()) {
                return MoveAside(file, "is no JSON object", document);
            }
            const JsonView root(document.tape, 0);
            if (const Optional<int64_t> version = GetParamInt(root, "version"); version && *version > kOrdersVersion) {
                return MoveAside(file, "was written by a newer editor", document);
            }
            const Optional<JsonView> projects = FindParam(root, "projects");
            if (!projects || !projects->IsArray()) {
                return MoveAside(file, "holds no list of projects", document);
            }
            document.usable = true;
            return {};
        }

        String StringMember(JsonView object, StringView key) {
            return GetParamString(object, key).value_or(String());
        }

        /// None for a row no request and no path can be made of; a file of it that is unusable is left out and counted into @p dropped
        Optional<ArtGenGpuSavedOrder> ReadOrder(JsonView row, bool ended, uint32_t& dropped) {
            ArtGenGpuSavedOrder order;
            order.key = StringMember(row, "key");
            order.url = StringMember(row, "url");
            order.id = StringMember(row, "id");
            order.app = StringMember(row, "app");
            order.preset = StringMember(row, "preset");
            order.order = StringMember(row, "order");
            order.error = StringMember(row, "error");
            order.sent = GetParamBool(row, "sent").value_or(false);
            order.cancelRequested = GetParamBool(row, "cancelRequested").value_or(false);
            const int64_t count = GetParamInt(row, "count").value_or(1);
            order.count = static_cast<int32_t>(std::clamp<int64_t>(count, 1, static_cast<int64_t>(kMaxArtGenGpuFiles)));
            if (const Optional<JsonView> context = FindParam(row, "context"); context && context->IsObject()) {
                order.context = SortedTextOf(*context);
            }
            if (!IsArtGenGpuId(order.key) || order.url.empty() || (!order.id.empty() && !IsArtGenGpuId(order.id)) || (!ended && order.id.empty() && order.order.empty())) {
                return std::nullopt;
            }
            if (ended) {
                const String word = StringMember(row, "end");
                order.end = word == "done" ? ArtGenGpuEnd::Done : (word == "canceled" ? ArtGenGpuEnd::Canceled : ArtGenGpuEnd::Failed);
            }
            if (const Optional<JsonView> files = FindParam(row, "files"); files && files->IsArray()) {
                for (const JsonView item : files->Items()) {
                    String name = StringMember(item, "name");
                    const Optional<int64_t> seed = GetParamInt(item, "seed");
                    if (!IsArtGenGpuFileName(name) || !seed || order.id.empty() || order.files.size() >= kMaxArtGenGpuFiles) {
                        ++dropped;
                        continue;
                    }
                    order.files.push_back({std::move(name), *seed});
                }
            }
            return order;
        }

        StringView EndWord(ArtGenGpuEnd end) {
            switch (end) {
                case ArtGenGpuEnd::Done:
                    return "done";
                case ArtGenGpuEnd::Canceled:
                    return "canceled";
                case ArtGenGpuEnd::Failed:
                case ArtGenGpuEnd::Open:
                    break;
            }
            return "failed";
        }

        void WriteOrder(JsonWriter& writer, const ArtGenGpuSavedOrder& order) {
            writer.BeginObject();
            writer.Member("app", StringView(order.app));
            if (order.cancelRequested) {
                writer.Member("cancelRequested", true);
            }
            if (!order.context.empty()) {
                writer.Key("context");
                writer.Raw(order.context);
            }
            writer.Member("count", order.count);
            if (order.end != ArtGenGpuEnd::Open) {
                writer.Member("end", EndWord(order.end));
            }
            if (!order.error.empty()) {
                writer.Member("error", StringView(order.error));
            }
            if (!order.files.empty()) {
                writer.Key("files");
                writer.BeginArray();
                for (const ArtGenGpuSavedFile& file : order.files) {
                    writer.BeginObject();
                    writer.Member("name", StringView(file.name));
                    writer.Member("seed", file.seed);
                    writer.EndObject();
                }
                writer.EndArray();
            }
            if (!order.id.empty()) {
                writer.Member("id", StringView(order.id));
            }
            writer.Member("key", StringView(order.key));
            if (!order.order.empty()) {
                writer.Member("order", StringView(order.order));
            }
            writer.Member("preset", StringView(order.preset));
            if (order.sent) {
                writer.Member("sent", true);
            }
            writer.Member("url", StringView(order.url));
            writer.EndObject();
        }

        String WriteProject(StringView root, const ArtGenGpuProjectOrders& orders) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            if (orders.last) {
                writer.Key("last");
                WriteOrder(writer, *orders.last);
            }
            if (orders.open) {
                writer.Key("open");
                WriteOrder(writer, *orders.open);
            }
            writer.Member("root", root);
            writer.EndObject();
            return text;
        }

    }  // namespace

    std::expected<ArtGenGpuOrdersLoad, String> LoadArtGenGpuOrders(const Path& userDirectory, StringView root) {
        Document document;
        if (const auto read = ReadDocument(userDirectory, document); !read) {
            return std::unexpected(read.error());
        }
        ArtGenGpuOrdersLoad load;
        load.notice = std::move(document.notice);
        if (!document.usable) {
            return load;
        }
        uint32_t dropped = 0;
        const Optional<JsonView> projects = FindParam(JsonView(document.tape, 0), "projects");
        for (const JsonView project : projects->Items()) {
            if (StringMember(project, "root") != root) {
                continue;
            }
            if (const Optional<JsonView> open = FindParam(project, "open")) {
                load.orders.open = ReadOrder(*open, false, dropped);
                dropped += load.orders.open ? 0 : 1;
            }
            if (const Optional<JsonView> last = FindParam(project, "last")) {
                load.orders.last = ReadOrder(*last, true, dropped);
                dropped += load.orders.last ? 0 : 1;
            }
            break;
        }
        if (dropped > 0) {
            const Path copy = BadFileOf(userDirectory / kArtGenGpuOrdersFile);
            if (const auto written = WritePrivateFile(copy.View(), document.text); !written) {
                return std::unexpected(Format("{} holds rows that cannot be read and no copy of it could be kept, so it is left as it is: {}", kArtGenGpuOrdersFile, written.error()));
            }
            LOG_WARNING("ArtGen GPU: {} rows of {} were not read; a copy is '{}'", dropped, kArtGenGpuOrdersFile, copy.View());
            load.notice = Format("{} rows of {} could not be read; the file was copied to {}", dropped, kArtGenGpuOrdersFile, PathFilename(copy.View()));
        }
        return load;
    }

    std::expected<void, String> SaveArtGenGpuOrders(const Path& userDirectory, StringView root, const ArtGenGpuProjectOrders& orders) {
        if (userDirectory.Empty()) {
            return std::unexpected(String("there is no folder to keep the orders in"));
        }
        Document document;
        if (const auto read = ReadDocument(userDirectory, document); !read) {
            return std::unexpected(read.error());
        }

        struct Row {
            StringView text;
            bool open = false;
        };
        Vector<Row> rows;
        JsonMemberMap members;
        if (document.usable) {
            const JsonView file(document.tape, 0);
            members.Assign(file, {"projects", "version"});
            const Optional<JsonView> projects = FindParam(file, "projects");
            for (const JsonView project : projects->Items()) {
                if (project.IsObject() && StringMember(project, "root") != root) {
                    rows.push_back({project.Raw(), FindParam(project, "open").has_value()});
                }
            }
        }
        // The list is in the order the projects changed in, so the one that changed now goes last
        const String changed = WriteProject(root, orders);
        if (orders.open || orders.last) {
            rows.push_back({changed, orders.open.has_value()});
        }
        while (rows.size() > kMaxArtGenGpuProjects) {
            auto oldest = std::find_if(rows.begin(), rows.end(), [](const Row& row) { return !row.open; });
            rows.erase(oldest == rows.end() ? rows.begin() : oldest);
        }

        members.SetWith("projects", [&rows](JsonWriter& writer) {
            writer.BeginArray();
            for (const Row& row : rows) {
                writer.Raw(row.text);
            }
            writer.EndArray();
        });
        members.SetWith("version", [](JsonWriter& writer) { writer.Value(kOrdersVersion); });
        String text;
        JsonWriter writer(text, kWriteIndent);
        members.Write(writer);
        text += '\n';
        if (text.size() > kMaxArtGenGpuOrdersFileBytes) {
            return std::unexpected(Format("the orders are too big to be kept in {}", kArtGenGpuOrdersFile));
        }
        const Path file = userDirectory / kArtGenGpuOrdersFile;
        return WritePrivateFile(file.View(), text);
    }

}  // namespace BECore
