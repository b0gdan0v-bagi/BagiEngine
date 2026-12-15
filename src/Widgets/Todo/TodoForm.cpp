#include "TodoForm.h"

#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kFallbackId = "entry";
        constexpr StringView kEngineArea = "engine";
        constexpr char kIdSeparator = '-';
        constexpr int kFirstSuffix = 2;
        constexpr int kMaxTodoIdAttempts = 1000;

        bool IsAsciiLower(char symbol) {
            return symbol >= 'a' && symbol <= 'z';
        }

        bool IsAsciiDigit(char symbol) {
            return symbol >= '0' && symbol <= '9';
        }

        char LowerAscii(char symbol) {
            return symbol >= 'A' && symbol <= 'Z' ? static_cast<char>(symbol - 'A' + 'a') : symbol;
        }

        bool IsBlank(char symbol) {
            return symbol == ' ' || symbol == '\t' || symbol == '\r' || symbol == '\n';
        }

        /// The title as a slug of any length: no `-` at either end
        String Slug(StringView title) {
            String slug;
            bool pendingSeparator = false;
            for (const char raw : title) {
                const char symbol = LowerAscii(raw);
                if (IsAsciiLower(symbol) || IsAsciiDigit(symbol)) {
                    if (pendingSeparator && !slug.empty()) {
                        slug += kIdSeparator;
                    }
                    pendingSeparator = false;
                    slug += symbol;
                } else {
                    pendingSeparator = true;
                }
            }
            return slug;
        }

        /// @p slug within @p limit bytes, cut at a `-` when one lies inside, without a `-` at the end
        String CutSlug(StringView slug, size_t limit) {
            if (slug.size() <= limit) {
                return String(slug);
            }
            size_t end = limit;
            if (slug[limit] != kIdSeparator) {
                const size_t separator = slug.substr(0, limit).rfind(kIdSeparator);
                if (separator != StringView::npos && separator > 0) {
                    end = separator;
                }
            }
            return String(slug.substr(0, end));
        }

        StringView Trimmed(StringView text) {
            while (!text.empty() && IsBlank(text.front())) {
                text.remove_prefix(1);
            }
            while (!text.empty() && IsBlank(text.back())) {
                text.remove_suffix(1);
            }
            return text;
        }

        bool EqualsIgnoringAsciiCase(StringView left, StringView right) {
            if (left.size() != right.size()) {
                return false;
            }
            for (size_t i = 0; i < left.size(); ++i) {
                if (LowerAscii(left[i]) != LowerAscii(right[i])) {
                    return false;
                }
            }
            return true;
        }

        bool Contains(const Vector<String>& list, StringView text) {
            for (const String& item : list) {
                if (item == text) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    String MakeTodoEntryId(StringView title, FunctionRef<bool(StringView)> isTaken) {
        String slug = Slug(title);
        if (slug.empty()) {
            slug = String(kFallbackId);
        }
        const String base = CutSlug(slug, kMaxTodoIdBytes);
        String id = base;
        for (int number = kFirstSuffix; number < kFirstSuffix + kMaxTodoIdAttempts && isTaken(id); ++number) {
            const String suffix = Format("-{}", number);
            id = CutSlug(base, kMaxTodoIdBytes - suffix.size());
            id += suffix;
        }
        return id;
    }

    Vector<String> SplitTodoTagText(StringView text) {
        Vector<String> tags;
        while (tags.size() < kMaxTodoTags && !text.empty()) {
            const size_t comma = text.find(',');
            const StringView item = Trimmed(text.substr(0, comma));
            text = comma == StringView::npos ? StringView() : text.substr(comma + 1);
            if (item.empty()) {
                continue;
            }
            String tag(CutTodoText(item, kMaxTodoLabelBytes));
            for (char& symbol : tag) {
                symbol = LowerAscii(symbol);
            }
            if (!Contains(tags, tag)) {
                tags.push_back(std::move(tag));
            }
        }
        return tags;
    }

    TodoTagSplit ClassifyTodoTags(const Vector<String>& typed, const Vector<TodoTag>& knownTags) {
        TodoTagSplit split;
        for (const String& tag : typed) {
            const TodoTag* known = nullptr;
            for (const TodoTag& candidate : knownTags) {
                if (EqualsIgnoringAsciiCase(candidate.name, tag)) {
                    known = &candidate;
                    break;
                }
            }
            if (known != nullptr) {
                if (!Contains(split.tags, known->name)) {
                    split.tags.push_back(known->name);
                }
            } else {
                split.newTags.push_back(tag);
            }
        }
        return split;
    }

    String ChooseDefaultArea(const Vector<TodoArea>& areas, StringView gameName) {
        const TodoArea* firstOpen = nullptr;
        const TodoArea* engine = nullptr;
        for (const TodoArea& area : areas) {
            if (area.stopped) {
                continue;
            }
            if (!gameName.empty() && EqualsIgnoringAsciiCase(area.id, gameName)) {
                return area.id;
            }
            if (engine == nullptr && area.id == kEngineArea) {
                engine = &area;
            }
            if (firstOpen == nullptr) {
                firstOpen = &area;
            }
        }
        if (engine != nullptr) {
            return engine->id;
        }
        if (firstOpen != nullptr) {
            return firstOpen->id;
        }
        return areas.empty() ? String() : areas.front().id;
    }

    String CheckTodoNewEntry(const TodoNewEntry& entry) {
        const StringView title = Trimmed(entry.title);
        if (title.empty()) {
            return "The title is empty.";
        }
        if (title.size() > kMaxTodoLabelBytes) {
            return Format("The title is longer than {} bytes.", kMaxTodoLabelBytes);
        }
        if (entry.body.size() > kMaxTodoTextBytes) {
            return Format("The text is longer than {} bytes.", kMaxTodoTextBytes);
        }
        if (entry.area.empty()) {
            return "No area is chosen.";
        }
        return {};
    }

}  // namespace BECore
