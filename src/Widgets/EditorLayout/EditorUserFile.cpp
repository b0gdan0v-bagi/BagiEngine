#include "EditorUserFile.h"

#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/EditorLayout/EditorFileLock.h>

namespace BECore {

    namespace {

        constexpr int kJsonIndent = 2;
        constexpr StringView kReplacedFileSuffix = ".bak";
        constexpr StringView kLockFileSuffix = ".lock";

        /// Whether @p text is one JSON object; @p tape borrows it
        bool ParseObject(StringView text, JsonTape& tape) {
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

        /// The write of WriteEditorJsonFile over what @p now says of the file
        std::expected<void, String> WriteOver(const Path& path, const UserFileRead& now, const JsonMemberMap& content, bool* copyDue) {
            if (now.state == UserFileState::Unreadable) {
                return std::unexpected(Format("'{}' is not saved: {}", path.View(), now.error));
            }
            JsonTape tape;
            if (now.state == UserFileState::Broken || (now.state == UserFileState::Text && !ParseObject(now.text, tape))) {
                const std::expected<Path, String> kept = MoveUserFileAside(path);
                if (!kept) {
                    return std::unexpected(Format("'{}' is not saved: {}", path.View(), kept.error()));
                }
                LOG_WARNING("Editor settings: the broken '{}' was kept as '{}'", path.View(), kept->View());
            }

            const String text = FormatFileText(content);
            const bool changes = copyDue != nullptr && *copyDue && KeepReplacedText(path, text);
            std::expected<void, String> written = WriteFileAtomically(path, text);
            if (written && changes) {
                *copyDue = false;
            }
            return written;
        }

    }  // namespace

    UserFileState ReadEditorJsonFile(const Path& path, String& text, JsonTape& tape) {
        UserFileRead read = ReadUserFile(path);
        text = std::move(read.text);
        if (read.state == UserFileState::Text && !ParseObject(text, tape)) {
            read.state = UserFileState::Broken;
            read.error = Format("'{}' is not a JSON object", path.View());
        }
        if (read.state == UserFileState::Unreadable || read.state == UserFileState::Broken) {
            LOG_WARNING("Editor settings: {}; using the defaults", read.error);
        }
        return read.state;
    }

    namespace EditorJson {

        void WarnWrongType(StringView file, StringView key, StringView expected) {
            LOG_WARNING("Editor settings: '{}' in {} is not {}; using the default", key, file, expected);
        }

        void ReadBool(JsonView object, StringView file, StringView key, bool& value) {
            if (!FindParam(object, key)) {
                return;
            }
            if (const Optional<bool> read = GetParamBool(object, key)) {
                value = *read;
            } else {
                WarnWrongType(file, key, "true or false");
            }
        }

        void ReadClampedNumber(JsonView object, StringView file, StringView key, float min, float max, float& value) {
            const Optional<JsonView> member = FindParam(object, key);
            if (!member) {
                return;
            }
            if (const Optional<double> number = member->AsDouble()) {
                value = eastl::clamp(static_cast<float>(*number), min, max);
            } else {
                WarnWrongType(file, key, "a number");
            }
        }

    }  // namespace EditorJson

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

    std::expected<void, String> WriteEditorJsonFile(const Path& path, const JsonMemberMap& content, bool* copyDue) {
        return WriteOver(path, ReadUserFile(path), content, copyDue);
    }

    UserFileState EditorSharedFile::Read(const Path& path, String& text, JsonTape& tape) {
        const UserFileState state = ReadEditorJsonFile(path, text, tape);
        _seen.reset();
        if (state == UserFileState::Text || state == UserFileState::Broken) {
            _seen = text;
        }
        _diverged = false;
        return state;
    }

    void EditorSharedFile::SetBase(const JsonMemberMap& own) {
        _base = FormatBaseText(own);
    }

    bool EditorSharedFile::IsChanged(const JsonMemberMap& own) const {
        return FormatBaseText(own) != _base;
    }

    std::expected<void, String> EditorSharedFile::Write(const Path& path, const JsonMemberMap& content, const JsonMemberMap& own, Span<const EditorMergeRule> rules, bool* copyDue,
                                                        uint32_t lockWaitMs) {
        const std::expected<EditorFileLock, String> lock = EditorFileLock::Acquire(Path(Format("{}{}", path.View(), kLockFileSuffix)), lockWaitMs);
        if (!lock) {
            return std::unexpected(Format("'{}' is not saved: {}", path.View(), lock.error()));
        }
        const UserFileRead now = ReadUserFile(path);
        Optional<String> current;
        if (now.state == UserFileState::Text || now.state == UserFileState::Broken) {
            current = now.text;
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
            }
        }

        // What another editor wrote into a file that cannot be read is not known: WriteOver refuses it
        std::expected<void, String> result = WriteOver(path, now, *written, copyDue);
        if (result) {
            _seen = FormatFileText(*written);
            _base = ownText;
        }
        return result;
    }

}  // namespace BECore
