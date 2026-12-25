#include "ArtGenNotices.h"

#include <BECore/Control/ControlParams.h>

namespace BECore {

    namespace {

        constexpr StringView kSectionHeading = "## Models";
        constexpr StringView kNextSection = "## ";
        constexpr StringView kNewFileTitle = "# Third-party notices";
        constexpr StringView kTableHeader = "| Path | Component | Version | Licence | Licence file | In a game |";
        constexpr StringView kTableRule = "|------|-----------|---------|---------|--------------|-----------|";
        constexpr StringView kCarriageReturn = "\r";

        struct Licence {
            StringView id;
            StringView cell;
            bool needsRow;
        };

        constexpr Licence kLicences[] = {
            {"CC0-1.0", "CC0 1.0, https://creativecommons.org/publicdomain/zero/1.0/", false},
            {"CC-BY-3.0", "CC BY 3.0, https://creativecommons.org/licenses/by/3.0/", true},
            {"CC-BY-4.0", "CC BY 4.0, https://creativecommons.org/licenses/by/4.0/", true},
        };

        const Licence* FindLicence(StringView id) {
            for (const Licence& licence : kLicences) {
                if (licence.id == id) {
                    return &licence;
                }
            }
            return nullptr;
        }

        /// The ids of the table as a sentence lists them: "a, b and c"
        String TakenLicences() {
            String list;
            for (size_t i = 0; i < std::size(kLicences); ++i) {
                if (i > 0) {
                    list.append(i + 1 == std::size(kLicences) ? " and " : ", ");
                }
                list.append(kLicences[i].id.data(), kLicences[i].id.size());
            }
            return list;
        }

        String RowOf(StringView path, const ArtGenAttribution& attribution) {
            const Licence* const licence = FindLicence(StringView(attribution.licence));
            return Format("| `{}` | \"{}\" by {}, {} | - | {} | none, the licence is at the address | ships |", path, attribution.title, attribution.author, attribution.source,
                          licence != nullptr ? licence->cell : StringView(attribution.licence));
        }

        /// The path a table row starts with, in backticks; empty for a line that is no such row
        StringView PathOfRow(StringView line) {
            if (line.empty() || line.front() != '|') {
                return {};
            }
            line.remove_prefix(1);
            while (!line.empty() && line.front() == ' ') {
                line.remove_prefix(1);
            }
            if (line.empty() || line.front() != '`') {
                return {};
            }
            line.remove_prefix(1);
            const size_t end = line.find('`');
            return end == StringView::npos ? StringView() : line.substr(0, end);
        }

        Vector<StringView> LinesOf(StringView text) {
            Vector<StringView> lines;
            size_t start = 0;
            while (start < text.size()) {
                const size_t end = text.find('\n', start);
                const size_t length = end == StringView::npos ? text.size() - start : end - start;
                StringView line = text.substr(start, length);
                if (line.ends_with(kCarriageReturn)) {
                    line.remove_suffix(1);
                }
                lines.push_back(line);
                start += length + 1;
            }
            return lines;
        }

        /// Where a new row goes: past the last table line of the section whose heading is at @p heading, else past its heading
        size_t EndOfTable(const Vector<StringView>& lines, size_t heading, bool& hasTable) {
            size_t end = heading + 1;
            hasTable = false;
            for (size_t i = heading + 1; i < lines.size() && !lines[i].starts_with(kNextSection); ++i) {
                if (lines[i].starts_with("|")) {
                    end = i + 1;
                    hasTable = true;
                }
            }
            return end;
        }

    }  // namespace

    bool ArtGenAttribution::NeedsRow() const {
        const Licence* const found = FindLicence(StringView(licence));
        return found == nullptr || found->needsRow;
    }

    std::expected<ArtGenAttribution, String> ReadArtGenAttribution(JsonView value) {
        if (!value.IsObject()) {
            return std::unexpected(String("'attribution' is not an object"));
        }
        ArtGenAttribution attribution;
        struct Field {
            StringView key;
            String& into;
        };
        for (const Field field : {Field{"title", attribution.title}, Field{"author", attribution.author}, Field{"source", attribution.source}, Field{"licence", attribution.licence}}) {
            const auto text = GetParamString(value, field.key);
            if (!text || text->empty()) {
                return std::unexpected(Format("'attribution' has no '{}'", field.key));
            }
            if (text->find_first_of("|`\r\n") != String::npos) {
                return std::unexpected(Format("'attribution.{}' holds a '|', a backtick or a line break", field.key));
            }
            field.into = *text;
        }
        if (FindLicence(StringView(attribution.licence)) == nullptr) {
            return std::unexpected(Format("the licence '{}' is not taken: {} are", attribution.licence, TakenLicences()));
        }
        return attribution;
    }

    String EditArtGenNotices(StringView text, StringView path, const Optional<ArtGenAttribution>& attribution) {
        const bool write = attribution && attribution->NeedsRow();
        const Vector<StringView> lines = LinesOf(text);
        const StringView newline = text.find("\r\n") != StringView::npos ? "\r\n" : "\n";

        Optional<size_t> present;
        Optional<size_t> heading;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (!present && PathOfRow(lines[i]) == path) {
                present = i;
            }
            if (!heading && lines[i] == kSectionHeading) {
                heading = i;
            }
        }
        if (!write && !present) {
            return String(text);
        }

        const String row = write ? RowOf(path, *attribution) : String();
        Vector<StringView> edited = lines;
        if (present) {
            if (write) {
                edited[*present] = StringView(row);
            } else {
                edited.erase(edited.begin() + static_cast<ptrdiff_t>(*present));
            }
        } else if (heading) {
            bool hasTable = false;
            const size_t at = EndOfTable(lines, *heading, hasTable);
            Vector<StringView> added;
            if (!hasTable) {
                added = {StringView(), kTableHeader, kTableRule};
            }
            added.push_back(StringView(row));
            edited.insert(edited.begin() + static_cast<ptrdiff_t>(at), added.begin(), added.end());
        } else {
            if (edited.empty()) {
                edited.push_back(kNewFileTitle);
            }
            if (!edited.back().empty()) {
                edited.push_back(StringView());
            }
            for (const StringView line : {kSectionHeading, StringView(), kTableHeader, kTableRule, StringView(row)}) {
                edited.push_back(line);
            }
        }

        String result;
        for (const StringView line : edited) {
            result.append(line.data(), line.size());
            result.append(newline.data(), newline.size());
        }
        return result;
    }

}  // namespace BECore
