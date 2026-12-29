#pragma once

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <Widgets/EditorLayout/UserFile.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * @brief Reads the per-user JSON file of the editor at @p path into @p text and tapes it (the tape borrows @p text, so both stay with the caller)
     *
     * `Text`: the tape holds one object. Otherwise @p tape holds nothing to use: `Absent` silently, `Unreadable` and `Broken` (it does not parse or is
     * no object) with one warning. Never writes.
     */
    [[nodiscard]] UserFileState ReadEditorJsonFile(const Path& path, String& text, JsonTape& tape);

    /**
     * @brief Call before @p path is replaced by @p replacement: a file with another text gets that text copied to `<path>.bak`
     *
     * Best effort: a copy that fails is a warning, and the caller writes all the same. False when the file holds @p replacement already, so
     * nothing is lost and the `.bak` stays as it is.
     */
    [[nodiscard]] bool KeepReplacedText(const Path& path, StringView replacement);

    /**
     * @brief Writes @p content atomically, decided by the file as it is now (UserFileState): one that cannot be read is left alone and the write
     * refused with a sentence; one that is no JSON object is moved aside first (MoveUserFileAside), and a failed move refuses
     *
     * With @p copyDue given and set, the text this write replaces is kept (KeepReplacedText), and the first write that changes the file clears the flag.
     */
    [[nodiscard]] std::expected<void, String> WriteEditorJsonFile(const Path& path, const JsonMemberMap& content, bool* copyDue = nullptr);

    /**
     * @brief The members of the editor's JSON files
     *
     * A reader leaves @p value when the member @p key is absent, and also, with a warning that names @p file, when it is of another type.
     */
    namespace EditorJson {

        void WarnWrongType(StringView file, StringView key, StringView expected);

        template <typename T>
        void SetValue(JsonMemberMap& map, StringView key, T value) {
            map.SetWith(key, [&](JsonWriter& writer) { writer.Value(value); });
        }

        void ReadBool(JsonView object, StringView file, StringView key, bool& value);

        /// An integer outside `[min, max]` is clamped into it
        template <typename T>
        void ReadClampedInt(JsonView object, StringView file, StringView key, int64_t min, int64_t max, T& value) {
            if (!FindParam(object, key)) {
                return;
            }
            if (const Optional<int64_t> read = GetParamInt(object, key)) {
                value = static_cast<T>(std::clamp<int64_t>(*read, min, max));
            } else {
                WarnWrongType(file, key, "an integer");
            }
        }

        /// A number outside `[min, max]` is clamped into it, one past what a double holds included
        void ReadClampedNumber(JsonView object, StringView file, StringView key, float min, float max, float& value);

    }  // namespace EditorJson

    /**
     * @brief How a save over another editor's text puts a changed member on it
     *
     * `Value` replaces it whole. `Object` merges it member by member, all the way down. The two lists keep the other editor's items and add those this
     * one added or moved, without duplicates and within the rule's limit.
     */
    CORE_ENUM(EditorMergeKind, uint8_t, Value, Object, OldestFirstList, NewestFirstList)

    /// The kind of one member of the file's object; a member no rule names is a `Value`
    struct EditorMergeRule {
        StringView key;
        EditorMergeKind kind = EditorMergeKind::Value;
        size_t limit = 0;  ///< the items a list keeps
    };

    /**
     * @brief One per-user JSON file that every running editor saves, as one owner of one editor sees it
     *
     * The owner reads it (Read), says what its state builds after that (SetBase) and saves its state (Write). While the file holds what was last read or
     * written here, a save writes the whole content. Once another writer changed it, every save until the next Read keeps what the file holds and puts on
     * it only what the owner changed since its last successful save: the members it set and those it dropped. The owner never takes the other values
     * into its state, so a value it did not change never looks changed later. A file that could not be read at Read counts as another writer's: it
     * is merged onto, never replaced.
     */
    class EditorSharedFile {
    public:
        /// ReadEditorJsonFile; the text read, or that there was no file, is remembered
        [[nodiscard]] UserFileState Read(const Path& path, String& text, JsonTape& tape);

        /// What the owner's state builds right after its load, not the file's text: a value it clamped or dropped is no change of its own
        void SetBase(const JsonMemberMap& own);

        /// Whether @p own, the owner's state now, differs from the last base: there is something to save
        [[nodiscard]] bool IsChanged(const JsonMemberMap& own) const;

        /**
         * @brief Writes under `<path>.lock`, waiting @p lockWaitMs for it, on the file as it is then
         *
         * @p content is the whole file for a save nobody else wrote before; @p own is the part of it that counts as the owner's state, the next base.
         * What the file is now decides as in WriteEditorJsonFile, which also says what @p copyDue does. On an error the file stays as it is; another
         * editor holding the lock is one.
         */
        [[nodiscard]] std::expected<void, String> Write(const Path& path, const JsonMemberMap& content, const JsonMemberMap& own, Span<const EditorMergeRule> rules, bool* copyDue = nullptr,
                                                        uint32_t lockWaitMs = kEditorFileLockWaitMs);

    private:
        Optional<String> _seen;  // the text last read or written; nothing: there was no file
        String _base;            // what the owner's state built then
        bool _diverged = false;
    };

}  // namespace BECore
