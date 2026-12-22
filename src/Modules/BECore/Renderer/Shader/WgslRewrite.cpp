#include "WgslRewrite.h"

namespace BECore {

    namespace {

        constexpr StringView kLocation = "@location(";
        constexpr StringView kBuiltin = "@builtin(";
        constexpr StringView kInterpolate = "@interpolate(";

        /// Appends where the number of each `@location` in [@p begin, @p end) of @p wgsl starts
        void FindLocations(StringView wgsl, size_t begin, size_t end, Vector<size_t>& found) {
            for (size_t at = wgsl.find(kLocation, begin); at < end; at = wgsl.find(kLocation, at + kLocation.size())) {
                found.push_back(at + kLocation.size());
            }
        }

        /// The members of the struct that the parameter @p parameter has the type of, empty when it names none
        StringView FindStructBody(StringView wgsl, StringView parameter) {
            const size_t colon = parameter.rfind(':');
            if (colon == StringView::npos) {
                return {};
            }
            StringView type = parameter.substr(colon + 1);
            while (!type.empty() && (type.front() == ' ' || type.front() == '\n')) {
                type.remove_prefix(1);
            }
            while (!type.empty() && (type.back() == ' ' || type.back() == '\n')) {
                type.remove_suffix(1);
            }
            const String head = Format("struct {}", type);
            for (size_t at = wgsl.find(StringView(head)); at != StringView::npos; at = wgsl.find(StringView(head), at + 1)) {
                const size_t open = wgsl.find_first_not_of(StringView(" \r\n"), at + head.size());
                if (open != StringView::npos && wgsl[open] == '{') {
                    const size_t close = wgsl.find('}', open);
                    return close == StringView::npos ? StringView() : wgsl.substr(open, close - open);
                }
            }
            return {};
        }

        /// Where the numbers of the locations of the vertex entry's inputs start, in the order of the parameters and of their members
        Vector<size_t> FindVertexInputs(StringView wgsl) {
            Vector<size_t> found;
            const size_t stage = wgsl.find("@vertex");
            const size_t entry = stage == StringView::npos ? stage : wgsl.find("fn ", stage);
            const size_t open = entry == StringView::npos ? entry : wgsl.find('(', entry);
            if (open == StringView::npos) {
                return found;
            }
            size_t depth = 0;
            size_t parameter = open + 1;
            for (size_t at = open; at < wgsl.size(); ++at) {
                const char symbol = wgsl[at];
                if (symbol == '(') {
                    ++depth;
                } else if (symbol == ')') {
                    --depth;
                }
                if (depth == 0 || (depth == 1 && symbol == ',')) {
                    const StringView text = wgsl.substr(parameter, at - parameter);
                    if (text.find(kLocation) != StringView::npos) {
                        FindLocations(wgsl, parameter, at, found);
                    } else if (const StringView body = FindStructBody(wgsl, text); !body.empty()) {
                        const auto begin = static_cast<size_t>(body.data() - wgsl.data());
                        FindLocations(wgsl, begin, begin + body.size(), found);
                    }
                    parameter = at + 1;
                }
                if (depth == 0) {
                    break;
                }
            }
            return found;
        }

    }  // namespace

    std::expected<String, String> SetWgslVertexLocations(StringView wgsl, Span<const uint32_t> locations) {
        const Vector<size_t> numbers = FindVertexInputs(wgsl);
        if (numbers.size() != locations.size()) {
            return std::unexpected(Format("the vertex entry of the WGSL has {} inputs with a location, the shader declares {}", numbers.size(), locations.size()));
        }
        String result;
        size_t copied = 0;
        for (size_t i = 0; i < numbers.size(); ++i) {
            result.append(wgsl.data() + copied, wgsl.data() + numbers[i]);
            result += Format("{}", locations[i]);
            copied = wgsl.find(')', numbers[i]);
        }
        result.append(wgsl.data() + copied, wgsl.data() + wgsl.size());
        return result;
    }

    String DropWgslStrayInterpolation(StringView wgsl) {
        String result;
        size_t copied = 0;
        for (size_t at = wgsl.find(kInterpolate); at != StringView::npos; at = wgsl.find(kInterpolate, at + 1)) {
            // slangc writes a member on a line of its own, with all its attributes
            const size_t before = wgsl.rfind('\n', at);
            const size_t begin = before == StringView::npos ? 0 : before + 1;
            const StringView line = wgsl.substr(begin, wgsl.find('\n', at) - begin);
            const size_t close = wgsl.find(')', at);
            if (close == StringView::npos || line.find(kLocation) != StringView::npos || line.find(kBuiltin) != StringView::npos) {
                continue;
            }
            result.append(wgsl.data() + copied, wgsl.data() + at);
            copied = close + 1;
        }
        result.append(wgsl.data() + copied, wgsl.data() + wgsl.size());
        return result;
    }

}  // namespace BECore
