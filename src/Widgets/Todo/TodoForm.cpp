#include "TodoForm.h"

#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kFallbackId = "entry";
        constexpr char kIdSeparator = '-';
        constexpr int kFirstSuffix = 2;
        constexpr int kMaxTodoIdAttempts = 1000;

        bool IsAsciiLower(char symbol) {
            return symbol >= 'a' && symbol <= 'z';
        }

        bool IsAsciiDigit(char symbol) {
            return symbol >= '0' && symbol <= '9';
        }

        /// The title as a slug of any length: no `-` at either end
        String Slug(StringView title) {
            String slug;
            bool pendingSeparator = false;
            for (const char raw : title) {
                const char symbol = LowerTodoAscii(raw);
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

        bool EqualsIgnoringAsciiCase(StringView left, StringView right) {
            if (left.size() != right.size()) {
                return false;
            }
            for (size_t i = 0; i < left.size(); ++i) {
                if (LowerTodoAscii(left[i]) != LowerTodoAscii(right[i])) {
                    return false;
                }
            }
            return true;
        }

    }  // namespace

    String MakeTodoEntryId(StringView title, StringView fallbackSuffix, FunctionRef<bool(StringView)> isTaken) {
        String slug = Slug(title);
        if (slug.empty()) {
            slug = fallbackSuffix.empty() ? String(kFallbackId) : Format("{}{}{}", kFallbackId, kIdSeparator, fallbackSuffix);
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
            const StringView item = TrimTodoText(text.substr(0, comma));
            text = comma == StringView::npos ? StringView() : text.substr(comma + 1);
            if (item.empty()) {
                continue;
            }
            String tag(CutTodoText(item, kMaxTodoLabelBytes));
            for (char& symbol : tag) {
                symbol = LowerTodoAscii(symbol);
            }
            if (!ContainsTodoString(tags, tag)) {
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
                if (!ContainsTodoString(split.tags, known->name)) {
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
            if (engine == nullptr && area.id == kTodoEngineArea) {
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
        const StringView title = TrimTodoText(entry.title);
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
