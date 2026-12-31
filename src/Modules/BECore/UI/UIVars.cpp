#include "UIVars.h"

#include <BECore/UI/UIValueText.h>
#include <EASTL/sort.h>

namespace BECore {

    void UIVars::Set(PoolString name, StringView value) {
        const auto it = _values.find(name);
        if (it == _values.end()) {
            _values.emplace(name, String(value.data(), value.size()));
            ++_version;
            return;
        }
        if (StringView(it->second) == value) {
            return;
        }
        it->second.assign(value.data(), value.size());
        ++_version;
    }

    void UIVars::Publish(PoolString name, StringView value) {
        _published.emplace(name, true);
        Set(name, value);
    }

    bool UIVars::IsPublished(PoolString name) const {
        return _published.find(name) != _published.end();
    }

    StringView UIVars::Get(PoolString name) const {
        const auto it = _values.find(name);
        return it == _values.end() ? StringView{} : StringView(it->second);
    }

    bool UIVars::Has(PoolString name) const {
        return _values.find(name) != _values.end();
    }

    Vector<PoolString> UIVars::GetSortedNames() const {
        Vector<PoolString> names;
        names.reserve(_values.size());
        for (const auto& [name, value] : _values) {
            names.push_back(name);
        }
        eastl::sort(names.begin(), names.end(), [](PoolString left, PoolString right) { return left.ToStringView() < right.ToStringView(); });
        return names;
    }

    uint32_t UIVars::CountUnder(PoolString name) const {
        if (name.Empty()) {
            return 0;
        }
        constexpr uint64_t kMaxCount = std::numeric_limits<uint32_t>::max();
        const StringView prefix = name.ToStringView();
        uint64_t sum = 0;
        for (const auto& [variable, value] : _values) {
            const StringView full = variable.ToStringView();
            if (!full.starts_with(prefix) || (full.size() > prefix.size() && full[prefix.size()] != '.')) {
                continue;
            }
            const Optional<double> number = UIText::ParseFiniteDouble(value);
            if (number && *number >= 1.0) {
                sum = std::min(sum + static_cast<uint64_t>(std::min(*number, static_cast<double>(kMaxCount))), kMaxCount);
            }
        }
        return static_cast<uint32_t>(sum);
    }

    bool UIVars::Remove(PoolString name) {
        _published.erase(name);
        if (_values.erase(name) == 0) {
            return false;
        }
        ++_version;
        return true;
    }

    void UIVars::Clear() {
        for (auto it = _values.begin(); it != _values.end();) {
            it = IsPublished(it->first) ? eastl::next(it) : _values.erase(it);
        }
        ++_version;
    }

    bool UIVars::HasPlaceholders(StringView text) {
        return text.find('{') != StringView::npos || text.find('}') != StringView::npos;
    }

    String UIVars::Expand(StringView text) const {
        String result;
        Expand(text, result);
        return result;
    }

    void UIVars::Expand(StringView text, String& result) const {
        result.clear();
        result.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (c == '{') {
                if (i + 1 < text.size() && text[i + 1] == '{') {
                    result += '{';
                    ++i;
                    continue;
                }
                const size_t close = text.find('}', i + 1);
                if (close == StringView::npos) {
                    result += c;  // unclosed: left as it is
                    continue;
                }
                const StringView name = text.substr(i + 1, close - i - 1);
                // Find, never Intern: a name nobody interned was never set, and a text that names a thousand unknown words must not grow the pool
                if (const Optional<PoolString> known = PoolString::Find(name)) {
                    const StringView value = Get(*known);
                    result.append(value.data(), value.size());
                }
                i = close;
            } else if (c == '}' && i + 1 < text.size() && text[i + 1] == '}') {
                result += '}';
                ++i;
            } else {
                result += c;
            }
        }
    }

}  // namespace BECore
