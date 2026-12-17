#include "TodoEntryFilter.h"

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Widgets/Todo/TodoLogin.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kStatusOpen = "open";
        constexpr StringView kStatusInProgress = "in progress";
        constexpr StringView kStatusReview = "review";
        constexpr StringView kStatusDeferred = "deferred";
        constexpr StringView kFactsSeparator = " \xC2\xB7 ";
        constexpr StringView kDashboardPath = "/app/roadmap";
        /// The card's facts line is one line of short labels; a store with long ones is cut
        constexpr size_t kMaxFactsBytes = 1024;

        bool EqualsNoCase(StringView left, StringView right) {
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

        /// @p needle is already lower case
        bool ContainsNoCase(StringView text, StringView needle) {
            if (needle.size() > text.size()) {
                return false;
            }
            const size_t last = text.size() - needle.size();
            for (size_t start = 0; start <= last; ++start) {
                size_t i = 0;
                while (i < needle.size() && LowerTodoAscii(text[start + i]) == needle[i]) {
                    ++i;
                }
                if (i == needle.size()) {
                    return true;
                }
            }
            return false;
        }

        bool SearchMatches(const TodoEntry& entry, StringView needle) {
            if (ContainsNoCase(entry.id, needle) || ContainsNoCase(entry.title, needle) || ContainsNoCase(entry.summary, needle) || ContainsNoCase(entry.statusNote, needle) ||
                ContainsNoCase(entry.body, needle)) {
                return true;
            }
            for (const String& tag : entry.tags) {
                if (ContainsNoCase(tag, needle)) {
                    return true;
                }
            }
            return false;
        }

        bool IsAboutHere(const TodoEntry& entry, const TodoEntryFocus& focus) {
            return (!focus.node.empty() && entry.aboutNode == focus.node) || (!focus.asset.empty() && entry.aboutAsset == focus.asset);
        }

        void AppendFact(String& facts, StringView part) {
            if (part.empty()) {
                return;
            }
            if (!facts.empty()) {
                facts.append(kFactsSeparator.data(), kFactsSeparator.size());
            }
            facts.append(part.data(), part.size());
        }

    }  // namespace

    Vector<uint32_t> FilterTodoEntries(const Vector<TodoEntry>& entries, const TodoEntryQuery& query, const TodoEntryFocus& focus) {
        Vector<uint32_t> rows;
        rows.reserve(entries.size());
        String needle(TrimTodoText(query.search));
        for (char& symbol : needle) {
            symbol = LowerTodoAscii(symbol);
        }
        for (uint32_t index = 0; index < entries.size(); ++index) {
            const TodoEntry& entry = entries[index];
            const bool wanted = (!query.mine || IsTodoEntryMine(entry, focus.person)) && (query.status.empty() || StatusMatches(entry, query.status)) &&
                                (query.area.empty() || entry.area == query.area) && (query.tag.empty() || ContainsTodoString(entry.tags, query.tag)) &&
                                (!query.aboutHere || IsAboutHere(entry, focus)) && (needle.empty() || SearchMatches(entry, needle));
            if (wanted) {
                rows.push_back(index);
            }
        }
        return rows;
    }

    Vector<String> TodoStatusChoices() {
        Vector<String> items;
        for (const StringView item : {kTodoStatusAny, kTodoStatusInbox, kTodoStatusOpen, kTodoStatusInProgress, kTodoStatusReview, kTodoStatusDeferred}) {
            items.emplace_back(item);
        }
        return items;
    }

    bool StatusMatches(const TodoEntry& entry, StringView choice) {
        if (choice == kTodoStatusAny) {
            return true;
        }
        if (choice == kTodoStatusInbox) {
            return entry.inbox;
        }
        if (choice == kTodoStatusOpen) {
            return entry.status == kStatusOpen;
        }
        if (choice == kTodoStatusInProgress) {
            return entry.status == kStatusInProgress;
        }
        if (choice == kTodoStatusReview) {
            return entry.status == kStatusReview;
        }
        if (choice == kTodoStatusDeferred) {
            return entry.status == kStatusDeferred;
        }
        return false;
    }

    Vector<String> CollectTodoTags(const Vector<TodoEntry>& entries) {
        Vector<String> tags;
        for (const TodoEntry& entry : entries) {
            for (const String& tag : entry.tags) {
                tags.push_back(tag);
            }
        }
        eastl::sort(tags.begin(), tags.end());
        tags.erase(eastl::unique(tags.begin(), tags.end()), tags.end());
        if (tags.size() > kMaxTodoTagRows) {
            tags.resize(kMaxTodoTagRows);
        }
        return tags;
    }

    bool IsTodoEntryMine(const TodoEntry& entry, StringView person) {
        return !person.empty() && EqualsNoCase(entry.filedBy, person);
    }

    String FormatTodoEntryFacts(const TodoEntry& entry) {
        String facts;
        AppendFact(facts, entry.area);
        String status = entry.status;
        if (!entry.statusDate.empty()) {
            status += status.empty() ? "" : " ";
            status += entry.statusDate;
        }
        AppendFact(facts, status);
        if (!entry.priority.empty()) {
            AppendFact(facts, Format("priority {}", entry.priority));
        }
        AppendFact(facts, entry.branch);
        if (!entry.filedBy.empty()) {
            AppendFact(facts, Format("filed by {}", entry.filedBy));
        }
        if (entry.version > 0) {
            AppendFact(facts, Format("version {}", entry.version));
        }
        return String(CutTodoText(facts, kMaxFactsBytes));
    }

    String MakeTodoDashboardUrl(StringView address, StringView area) {
        const auto checked = CheckTodoAddress(address);
        if (!checked) {
            return {};
        }
        String url = Format("{}{}", *checked, kDashboardPath);
        if (!area.empty()) {
            url += Format("?area={}", PercentEncodeTodoText(area));
        }
        return url;
    }

}  // namespace BECore
