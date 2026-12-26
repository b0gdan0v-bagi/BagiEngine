#include "ExportWebApp.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Text/Utf8.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/Export/ExportProject.h>

namespace BECore {

    namespace {

        constexpr StringView kWebFolder = "web";
        constexpr StringView kAppFile = "app.json";
        constexpr StringView kIconsFolder = "icons";
        constexpr StringView kAppleTouchIcon = "apple-touch-icon.png";
        constexpr StringView kWebManifest = "manifest.webmanifest";
        constexpr StringView kOrientations[] = {"any", "landscape", "portrait"};
        constexpr StringView kDefaultOrientation = "any";
        constexpr StringView kDefaultColor = "#101114";
        constexpr size_t kColorLength = 7;
        constexpr int kHexRadix = 16;
        /// The sizes Chrome asks of an installable page; the larger one is the touch icon too
        constexpr uint32_t kSmallIconSize = 192;
        constexpr uint32_t kLargeIconSize = 512;
        constexpr StringView kGeneratedIconPurpose = "any maskable";
        constexpr int kManifestIndent = 2;

        /// The last member of that name wins, as in the dictionary the script reads
        Optional<JsonView> FindLast(const JsonView& object, StringView key) {
            Optional<JsonView> found;
            for (const JsonMember member : object.Members()) {
                if (member.key.TextEquals(key)) {
                    found = member.value;
                }
            }
            return found;
        }

        /// The member @p key, nothing for a missing one and for `null`
        Optional<JsonView> FindSet(const JsonView& object, StringView key) {
            const Optional<JsonView> found = FindLast(object, key);
            return found && found->IsNull() ? Optional<JsonView>{} : found;
        }

        /// A refused value as a sentence shows it: a string in quotes, anything else as the file writes it
        String ShownValue(const JsonView& value) {
            String text;
            if (value.ReadText(text)) {
                return Format("'{}'", text);
            }
            const StringView raw = value.Raw();
            return String(raw.data(), raw.size());
        }

        bool IsBlank(StringView text) {
            size_t pos = 0;
            while (pos < text.size()) {
                if (!IsExportBlank(Utf8::DecodeNext(text, pos))) {
                    return false;
                }
            }
            return true;
        }

        std::expected<Optional<String>, String> ReadTextMember(const JsonView& app, StringView key, StringView shown) {
            const Optional<JsonView> value = FindSet(app, key);
            if (!value) {
                return Optional<String>{};
            }
            String text;
            if (!value->ReadText(text) || IsBlank(StringView(text.data(), text.size()))) {
                return std::unexpected(Format("{}: `{}` must be a non-empty string", shown, key));
            }
            return Optional<String>{eastl::move(text)};
        }

        /// `#rrggbb` as three bytes
        Optional<Array<uint8_t, 3>> ParseColor(StringView text) {
            if (text.size() != kColorLength || text.front() != '#') {
                return {};
            }
            Array<uint8_t, 3> color{};
            for (size_t channel = 0; channel < color.size(); ++channel) {
                const char* first = text.data() + 1 + channel * 2;
                const auto parsed = std::from_chars(first, first + 2, color[channel], kHexRadix);
                if (parsed.ec != std::errc{} || parsed.ptr != first + 2) {
                    return {};
                }
            }
            return color;
        }

        std::expected<String, String> ReadColor(const JsonView& app, StringView key, StringView shown) {
            const Optional<JsonView> value = FindSet(app, key);
            if (!value) {
                return String(kDefaultColor.data(), kDefaultColor.size());
            }
            String text;
            if (!value->ReadText(text) || !ParseColor(StringView(text.data(), text.size()))) {
                return std::unexpected(Format("{}: `{}` must be a color like {}, not {}", shown, key, kDefaultColor, ShownValue(*value)));
            }
            return text;
        }

        /// One icon of the file at @p appFile, checked against the disk; @p folder is that file's, canonical
        std::expected<ExportWebIcon, String> ReadIcon(const JsonView& entry, const Path& folder, StringView appFile) {
            String src;
            const Optional<JsonView> named = entry.IsObject() ? FindLast(entry, "src") : Optional<JsonView>{};
            if (!named || !named->ReadText(src) || src.empty()) {
                return std::unexpected(Format("{}: every icon needs a `src` string", appFile));
            }
            auto resolved = WeaklyCanonicalPath((folder / src).View());
            if (!resolved) {
                return std::unexpected(Format("{}: icon {}: {}", appFile, src, resolved.error()));
            }
            ExportWebIcon icon;
            icon.source = Path(eastl::move(*resolved));
            const StringView source = icon.source.View();
            const StringView root = folder.View();
            if (source != root && !(source.starts_with(root) && source.substr(root.size()).starts_with("/"))) {
                return std::unexpected(Format("{}: icon {} is outside the folder of the file", appFile, src));
            }
            const Optional<FileInfo> info = GetFileInfo(source);
            if (!info || info->kind != FileKind::File) {
                return std::unexpected(Format("{}: icon {} not found", appFile, src));
            }
            const auto size = ReadPngSize(icon.source);
            if (!size || size->first == 0 || size->second == 0) {
                return std::unexpected(Format("{}: icon {} is not a PNG", appFile, src));
            }
            icon.area = static_cast<uint64_t>(size->first) * size->second;
            const StringView name = PathFilename(source);
            icon.name.assign(name.data(), name.size());

            icon.sizes = Format("{}x{}", size->first, size->second);
            if (const Optional<JsonView> sizes = FindLast(entry, "sizes")) {
                if (!sizes->ReadText(icon.sizes) || icon.sizes.empty()) {
                    return std::unexpected(Format("{}: icon {}: `sizes` and `purpose` must be strings", appFile, src));
                }
            }
            if (const Optional<JsonView> purpose = FindSet(entry, "purpose")) {
                String text;
                if (!purpose->ReadText(text)) {
                    return std::unexpected(Format("{}: icon {}: `sizes` and `purpose` must be strings", appFile, src));
                }
                icon.purpose = eastl::move(text);
            }
            return icon;
        }

        std::expected<Vector<ExportWebIcon>, String> ReadIcons(const JsonView& app, const Path& project, StringView shown) {
            Vector<ExportWebIcon> icons;
            const Optional<JsonView> list = FindLast(app, "icons");
            if (!list) {
                return icons;
            }
            if (!list->IsArray()) {
                return std::unexpected(Format("{}: `icons` must be a list", shown));
            }
            const auto folder = WeaklyCanonicalPath((project / kWebFolder).View());
            if (!folder) {
                return std::unexpected(folder.error());
            }
            for (const JsonView entry : list->Items()) {
                auto icon = ReadIcon(entry, Path(*folder), shown);
                if (!icon) {
                    return std::unexpected(icon.error());
                }
                icons.push_back(eastl::move(*icon));
            }
            for (const ExportWebIcon& icon : icons) {
                const auto sameName = [&icon](const ExportWebIcon& other) { return other.name == icon.name; };
                if (eastl::count_if(icons.begin(), icons.end(), sameName) > 1 || icon.name == kAppleTouchIcon) {
                    return std::unexpected(Format("{}: the icon file name {} is used twice or is reserved: icons are copied by their file name", shown, icon.name));
                }
            }
            return icons;
        }

        /// The members of @p object (an empty object for a project with no file) over the defaults
        std::expected<ExportWebApp, String> ParseApp(const JsonView& object, const Path& project, StringView shown, StringView defaultName) {
            ExportWebApp app;
            auto name = ReadTextMember(object, "name", shown);
            if (!name) {
                return std::unexpected(name.error());
            }
            app.name = *name ? eastl::move(**name) : String(defaultName.data(), defaultName.size());

            app.orientation.assign(kDefaultOrientation.data(), kDefaultOrientation.size());
            if (const Optional<JsonView> orientation = FindLast(object, "orientation")) {
                if (!orientation->ReadText(app.orientation) ||
                    eastl::find(eastl::begin(kOrientations), eastl::end(kOrientations), StringView(app.orientation.data(), app.orientation.size())) == eastl::end(kOrientations)) {
                    return std::unexpected(Format("{}: `orientation` must be one of any, landscape, portrait, not {}", shown, ShownValue(*orientation)));
                }
            }

            auto icons = ReadIcons(object, project, shown);
            if (!icons) {
                return std::unexpected(icons.error());
            }
            app.icons = eastl::move(*icons);

            auto shortName = ReadTextMember(object, "short_name", shown);
            if (!shortName) {
                return std::unexpected(shortName.error());
            }
            app.shortName = *shortName ? eastl::move(**shortName) : app.name;

            auto background = ReadColor(object, "background_color", shown);
            if (!background) {
                return std::unexpected(background.error());
            }
            app.backgroundColor = eastl::move(*background);
            auto theme = ReadColor(object, "theme_color", shown);
            if (!theme) {
                return std::unexpected(theme.error());
            }
            app.themeColor = eastl::move(*theme);
            return app;
        }

        std::expected<Vector<uint8_t>, String> FlatColorPng(uint32_t side, const Array<uint8_t, 3>& color) {
            PixelBuffer image;
            image.width = side;
            image.height = side;
            image.rgba.resize(static_cast<size_t>(side) * side * kBytesPerPixel);
            for (size_t at = 0; at < image.rgba.size(); at += kBytesPerPixel) {
                image.rgba[at] = color[0];
                image.rgba[at + 1] = color[1];
                image.rgba[at + 2] = color[2];
                image.rgba[at + 3] = UINT8_MAX;
            }
            auto png = EncodePng(image, 0);
            if (!png) {
                return std::unexpected(png.error());
            }
            return eastl::move(png->bytes);
        }

        std::expected<void, String> WriteBytes(const Path& file, const Vector<uint8_t>& bytes) {
            return WriteFileAtomically(file.View(), Span<const uint8_t>(bytes.data(), bytes.size()), WriteDurability::Flushed);
        }

        /// An icon as the web manifest lists it
        struct ListedIcon {
            String name;
            String sizes;
            Optional<String> purpose;
        };

        /// Puts the project's icons, or the flat ones, into @p folder and the touch icon beside them
        std::expected<Vector<ListedIcon>, String> WriteIcons(const ExportWebApp& app, const Path& folder) {
            Vector<ListedIcon> listed;
            if (!app.icons.empty()) {
                for (const ExportWebIcon& icon : app.icons) {
                    if (auto copied = CopyFileTo(icon.source.View(), (folder / icon.name).View()); !copied) {
                        return std::unexpected(copied.error());
                    }
                    listed.push_back(ListedIcon{icon.name, icon.sizes, icon.purpose});
                }
                const auto largest = eastl::max_element(app.icons.begin(), app.icons.end(), [](const ExportWebIcon& left, const ExportWebIcon& right) { return left.area < right.area; });
                if (auto copied = CopyFileTo(largest->source.View(), (folder / kAppleTouchIcon).View()); !copied) {
                    return std::unexpected(copied.error());
                }
                return listed;
            }
            const Optional<Array<uint8_t, 3>> color = ParseColor(StringView(app.themeColor.data(), app.themeColor.size()));
            if (!color) {
                return std::unexpected(Format("'{}' is no color", app.themeColor));
            }
            for (const uint32_t side : {kSmallIconSize, kLargeIconSize}) {
                auto png = FlatColorPng(side, *color);
                if (!png) {
                    return std::unexpected(png.error());
                }
                const String name = Format("icon-{}.png", side);
                if (auto written = WriteBytes(folder / name, *png); !written) {
                    return std::unexpected(written.error());
                }
                if (side == kLargeIconSize) {
                    if (auto written = WriteBytes(folder / kAppleTouchIcon, *png); !written) {
                        return std::unexpected(written.error());
                    }
                }
                listed.push_back(ListedIcon{name, Format("{}x{}", side, side), String(kGeneratedIconPurpose.data(), kGeneratedIconPurpose.size())});
            }
            return listed;
        }

        String WebManifestText(const ExportWebApp& app, const Vector<ListedIcon>& icons) {
            String text;
            JsonWriter writer(text, kManifestIndent);
            writer.BeginObject();
            writer.Member("name", app.name);
            writer.Member("short_name", app.shortName);
            writer.Member("id", "./");
            writer.Member("start_url", "./");
            writer.Member("scope", "./");
            writer.Member("display", "fullscreen");
            writer.Key("display_override");
            writer.BeginArray();
            writer.Value("fullscreen");
            writer.Value("standalone");
            writer.EndArray();
            writer.Member("orientation", app.orientation);
            writer.Member("background_color", app.backgroundColor);
            writer.Member("theme_color", app.themeColor);
            writer.Key("icons");
            writer.BeginArray();
            for (const ListedIcon& icon : icons) {
                writer.BeginObject();
                writer.Member("src", Format("{}/{}", kIconsFolder, icon.name));
                writer.Member("sizes", icon.sizes);
                writer.Member("type", "image/png");
                if (icon.purpose && !icon.purpose->empty()) {
                    writer.Member("purpose", *icon.purpose);
                }
                writer.EndObject();
            }
            writer.EndArray();
            writer.EndObject();
            text.push_back('\n');
            return text;
        }

    }  // namespace

    std::expected<ExportWebApp, String> ReadExportWebApp(const Path& project, StringView defaultName) {
        const Path file = project / kWebFolder / kAppFile;
        const StringView shown = file.View();
        String text = "{}";
        if (const Optional<FileInfo> info = GetFileInfo(shown); info && info->kind == FileKind::File) {
            auto read = ReadTextFile(shown);
            if (!read) {
                return std::unexpected(Format("cannot read {}: {}", shown, read.error()));
            }
            text = eastl::move(*read);
        }
        JsonTape tape;
        if (const auto parsed = tape.Parse(StringView(text.data(), text.size())); !parsed) {
            return std::unexpected(Format("{} is not valid JSON: {} at offset {}", shown, parsed.error().message, parsed.error().offset));
        }
        const JsonView object(tape, 0);
        if (!object.IsObject()) {
            return std::unexpected(Format("{} must hold a JSON object", shown));
        }
        return ParseApp(object, project, shown, defaultName);
    }

    std::expected<Vector<String>, String> WriteExportWebApp(const ExportWebApp& app, const Path& page) {
        const Path folder = page / kIconsFolder;
        if (GetFileInfo(folder.View())) {
            if (auto removed = RemoveTree(folder.View()); !removed) {
                return std::unexpected(removed.error());
            }
        }
        if (auto made = CreateDirectories(folder.View()); !made) {
            return std::unexpected(made.error());
        }
        const auto icons = WriteIcons(app, folder);
        if (!icons) {
            return std::unexpected(icons.error());
        }
        const String manifest = WebManifestText(app, *icons);
        if (auto written = WriteFileAtomically((page / kWebManifest).View(), StringView(manifest.data(), manifest.size()), WriteDurability::Flushed); !written) {
            return std::unexpected(written.error());
        }
        Vector<String> names{String(kWebManifest.data(), kWebManifest.size())};
        for (const ListedIcon& icon : *icons) {
            names.push_back(Format("{}/{}", kIconsFolder, icon.name));
        }
        names.push_back(Format("{}/{}", kIconsFolder, kAppleTouchIcon));
        return names;
    }

}  // namespace BECore
