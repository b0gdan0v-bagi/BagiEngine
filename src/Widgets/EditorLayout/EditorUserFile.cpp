#include "EditorUserFile.h"

#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/EditorLayout/EditorFileLock.h>

namespace BECore {

    namespace {

        constexpr int kJsonIndent = 2;
        constexpr StringView kBadFileSuffix = ".bad";
        constexpr StringView kReplacedFileSuffix = ".bak";
        constexpr StringView kLockFileSuffix = ".lock";
        // A UTF-8 byte order mark that Notepad writes: the tape refuses it, and a file the user edited by hand must not be moved to `.bad` for it
        constexpr StringView kUtf8Bom = "\xEF\xBB\xBF";

        /// Whether @p text is one JSON object; @p tape borrows it
        bool ParseObject(StringView text, JsonTape& tape) {
            if (text.starts_with(kUtf8Bom)) {
                text.remove_prefix(kUtf8Bom.size());
            }
            return tape.Parse(text) && JsonView(tape, 0).IsObject();
        }

        String FormatFileText(const JsonMemberMap& content) {
            String text;
            JsonWriter writer(text, kJsonIndent);
            content.Write(writer);
            text.push_back('\n');
            return text;
        }

        /// One line, the same for the same members, so that two values of a base can be compared by their text
        String FormatBaseText(const JsonMemberMap& own) {
            String text;
            JsonWriter writer(text);
            own.Write(writer);
            return text;
        }

        Vector<String> ReadStrings(JsonView array) {
            Vector<String> strings;
            String text;
            for (const JsonView item : array.Items()) {
                if (item.ReadText(text)) {
                    strings.push_back(text);
                }
            }
            return strings;
        }

        bool Holds(const Vector<String>& strings, const String& text) {
            return eastl::find(strings.begin(), strings.end(), text) != strings.end();
        }

        /// All three lists oldest first. What this editor added or moved is the shortest tail of @p own whose removal leaves items of @p base in their order
        Vector<String> MergeOldestFirst(const Vector<String>& theirs, const Vector<String>& base, const Vector<String>& own, size_t limit) {
            size_t kept = 0;
            for (const String& entry : base) {
                if (kept < own.size() && own[kept] == entry) {
                    ++kept;
                }
            }
            const Vector<String> added(own.begin() + static_cast<ptrdiff_t>(kept), own.end());
            Vector<String> merged;
            for (const String& entry : theirs) {
                if (!Holds(added, entry) && !Holds(merged, entry)) {
                    merged.push_back(entry);
                }
            }
            for (const String& entry : added) {
                if (!Holds(merged, entry)) {
                    merged.push_back(entry);
                }
            }
            if (merged.size() > limit) {
                merged.erase(merged.begin(), merged.end() - static_cast<ptrdiff_t>(limit));
            }
            return merged;
        }

        void MergeList(JsonMemberMap& theirs, StringView key, JsonView base, JsonView own, const EditorMergeRule& rule) {
            Vector<String> held;
            JsonTape tape;
            if (const String* const text = theirs.Find(key); text != nullptr && tape.Parse(*text)) {
                held = ReadStrings(JsonView(tape, 0));
            }
            Vector<String> before = ReadStrings(base);
            Vector<String> mine = ReadStrings(own);
            const bool newestFirst = rule.kind == EditorMergeKind::NewestFirstList;
            if (newestFirst) {
                eastl::reverse(held.begin(), held.end());
                eastl::reverse(before.begin(), before.end());
                eastl::reverse(mine.begin(), mine.end());
            }
            Vector<String> merged = MergeOldestFirst(held, before, mine, rule.limit);
            if (newestFirst) {
                eastl::reverse(merged.begin(), merged.end());
            }
            theirs.SetWith(key, [&](JsonWriter& writer) {
                writer.BeginArray();
                for (const String& entry : merged) {
                    writer.Value(StringView(entry));
                }
                writer.EndArray();
            });
        }

        void MergeMembers(JsonMemberMap& theirs, JsonView base, JsonView own, Span<const EditorMergeRule> rules, bool inside);

        /// @p own is not valid for a member the owner dropped: what it had of it goes, what another editor added to it stays
        void MergeObject(JsonMemberMap& theirs, StringView key, Optional<JsonView> base, JsonView own) {
            JsonMemberMap object;
            JsonTape tape;
            const String* const text = theirs.Find(key);
            const bool held = text != nullptr && ParseObject(*text, tape);
            if (held) {
                object.Assign(JsonView(tape, 0), {});
            }
            MergeMembers(object, base.value_or(JsonView()), own, {}, true);
            if (object.Empty()) {
                if (!own.IsValid()) {
                    theirs.Erase(key);
                    return;
                }
                // Another editor dropped it and this one added nothing to it
                if (!held && base) {
                    return;
                }
            }
            theirs.SetWith(key, [&](JsonWriter& writer) { object.Write(writer); });
        }

        EditorMergeRule FindRule(Span<const EditorMergeRule> rules, StringView key) {
            for (const EditorMergeRule& rule : rules) {
                if (rule.key == key) {
                    return rule;
                }
            }
            return {};
        }

        /// Puts on @p theirs what @p own changed against @p base; @p inside an object that is merged, where every object is merged too
        void MergeMembers(JsonMemberMap& theirs, JsonView base, JsonView own, Span<const EditorMergeRule> rules, bool inside) {
            String key;
            for (const JsonMember member : own.Members()) {
                member.key.ReadText(key);
                const Optional<JsonView> before = base.Find(key);
                if (before && before->Raw() == member.value.Raw()) {
                    continue;
                }
                const EditorMergeRule rule = FindRule(rules, key);
                const bool list = rule.kind == EditorMergeKind::OldestFirstList || rule.kind == EditorMergeKind::NewestFirstList;
                if (member.value.IsObject() && (inside || rule.kind == EditorMergeKind::Object)) {
                    MergeObject(theirs, key, before, member.value);
                } else if (member.value.IsArray() && list) {
                    MergeList(theirs, key, before.value_or(JsonView()), member.value, rule);
                } else {
                    theirs.Set(key, member.value.Raw());
                }
            }
            for (const JsonMember member : base.Members()) {
                member.key.ReadText(key);
                if (own.Find(key)) {
                    continue;
                }
                if (member.value.IsObject() && (inside || FindRule(rules, key).kind == EditorMergeKind::Object)) {
                    MergeObject(theirs, key, member.value, JsonView());
                } else {
                    theirs.Erase(key);
                }
            }
        }

    }  // namespace

    bool ReadEditorJsonFile(const Path& path, String& text, JsonTape& tape, bool& unreadable) {
        unreadable = false;
        if (!GetFileInfo(path)) {
            return false;
        }
        unreadable = true;
        std::expected<String, String> read = ReadTextFile(path);
        if (!read) {
            LOG_WARNING("Editor settings: {}; using the defaults", read.error());
            return false;
        }
        text = std::move(*read);
        if (!ParseObject(text, tape)) {
            LOG_WARNING("Editor settings: '{}' is not a JSON object; using the defaults", path.View());
            return false;
        }
        unreadable = false;
        return true;
    }

    bool KeepReplacedText(const Path& path, StringView replacement) {
        if (!GetFileInfo(path)) {
            return true;
        }
        const std::expected<String, String> old = ReadTextFile(path);
        if (old && StringView(*old) == replacement) {
            return false;
        }
        const Path copy(Format("{}{}", path.View(), kReplacedFileSuffix));
        const std::expected<void, String> kept = old ? WriteFileAtomically(copy, StringView(*old)) : std::unexpected(old.error());
        if (!kept) {
            LOG_WARNING("Editor settings: no copy of '{}' as it was: {}", path.View(), kept.error());
        }
        return true;
    }

    std::expected<void, String> WriteEditorJsonFile(const Path& path, const JsonMemberMap& content, bool& unreadable, bool* copyDue) {
        // Moved aside once: the next write replaces a file the editor wrote itself
        if (unreadable) {
            const Path backup(Format("{}{}", path.View(), kBadFileSuffix));
            if (GetFileInfo(path)) {
                if (const std::expected<void, String> moved = RenameFile(path, backup); !moved) {
                    return std::unexpected(Format("The unreadable '{}' is not replaced: {}", path.View(), moved.error()));
                }
                LOG_WARNING("Editor settings: the unreadable '{}' was kept as '{}'", path.View(), backup.View());
            }
            unreadable = false;
        }

        const String text = FormatFileText(content);
        const bool changes = copyDue != nullptr && *copyDue && KeepReplacedText(path, text);
        std::expected<void, String> written = WriteFileAtomically(path, text);
        if (written && changes) {
            *copyDue = false;
        }
        return written;
    }

    bool EditorSharedFile::Read(const Path& path, String& text, JsonTape& tape) {
        const bool read = ReadEditorJsonFile(path, text, tape, _unreadable);
        _seen.reset();
        if (read || _unreadable) {
            _seen = text;
        }
        _diverged = false;
        return read;
    }

    void EditorSharedFile::SetBase(const JsonMemberMap& own) {
        _base = FormatBaseText(own);
    }

    std::expected<void, String> EditorSharedFile::Write(const Path& path, const JsonMemberMap& content, const JsonMemberMap& own, Span<const EditorMergeRule> rules, bool* copyDue) {
        const std::expected<EditorFileLock, String> lock = EditorFileLock::Acquire(Path(Format("{}{}", path.View(), kLockFileSuffix)));
        if (!lock) {
            return std::unexpected(Format("'{}' is not saved: {}", path.View(), lock.error()));
        }
        Optional<String> current;
        if (GetFileInfo(path)) {
            std::expected<String, String> read = ReadTextFile(path);
            if (read) {
                current = std::move(*read);
            } else if (!_unreadable) {
                // What another editor wrote is not known, so it cannot be kept
                return std::unexpected(Format("'{}' is not saved: {}", path.View(), read.error()));
            }
        }
        _diverged = _diverged || current != _seen;

        const JsonMemberMap* written = &content;
        JsonMemberMap merged;
        const String ownText = FormatBaseText(own);
        if (_diverged && current) {
            JsonTape theirs;
            if (ParseObject(*current, theirs)) {
                merged.Assign(JsonView(theirs, 0), {});
                JsonTape base;
                JsonTape mine;
                // An owner with no base has changed every member it holds
                const bool hasBase = ParseObject(_base, base);
                if (ParseObject(ownText, mine)) {
                    MergeMembers(merged, hasBase ? JsonView(base, 0) : JsonView(), JsonView(mine, 0), rules, false);
                }
                written = &merged;
                // Another editor made it a good file again: nothing to move aside
                _unreadable = false;
            } else {
                _unreadable = true;
            }
        }

        std::expected<void, String> result = WriteEditorJsonFile(path, *written, _unreadable, copyDue);
        if (result) {
            _seen = FormatFileText(*written);
            _base = ownText;
        }
        return result;
    }

}  // namespace BECore
