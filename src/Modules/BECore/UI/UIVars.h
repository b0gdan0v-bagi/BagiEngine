#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <type_traits>

namespace BECore {

    /**
     * @brief The variables that UI text is bound to: game code sets a value, a label that shows `{name}` follows it.
     *
     * `UIVars` is a table of name to text with a version that grows on every change, and nothing more: there is no expression language. Game code writes
     * `CoreManager::GetUIVars().Set("score"_intern, 120)`; a label with `text="Score: {score}"` expands its text when the version changed, so an unchanged screen
     * costs one comparison per label. A name nobody set expands to nothing; `{{` and `}}` are a literal brace. Main thread only.
     */
    class UIVars {
    public:
        /// Sets a variable. A value equal to the current one changes nothing, so the version stays and no label is laid out again
        void Set(PoolString name, StringView value);

        /// A number is written the way Format() writes it ("120", "0.5")
        template <typename T>
        requires std::is_arithmetic_v<T> void Set(PoolString name, T value) {
            const String text = Format("{}", value);
            Set(name, StringView(text));
        }

        /// Set() of a variable that mirrors content, not the game's state: Clear() keeps it and IsPublished() tells it apart, until Remove()
        void Publish(PoolString name, StringView value);

        [[nodiscard]] bool IsPublished(PoolString name) const;

        /// The value of a variable, or an empty text when nobody set it
        [[nodiscard]] StringView Get(PoolString name) const;

        [[nodiscard]] bool Has(PoolString name) const;

        /// How many names are set
        [[nodiscard]] size_t GetCount() const {
            return _values.size();
        }

        /// Every name that is set, in the order of the texts: a walk that is the same in every run
        [[nodiscard]] Vector<PoolString> GetSortedNames() const;

        /// What a badge counts: the sum over @p name and every `name.*` of the whole part of each value that is a finite number of 1 or more; any other value counts 0.
        /// Saturates at the largest uint32_t; an empty name is 0. One walk of the variables, no allocation
        [[nodiscard]] uint32_t CountUnder(PoolString name) const;

        /// @return true when the variable existed
        bool Remove(PoolString name);

        /// Drops every variable but the published ones (a new game, and tests between cases)
        void Clear();

        /// Grows on every change; never goes back, not even after Clear()
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

        /// The address of the counter behind GetVersion(), for `DerivedReads::AddSource`; valid as long as the table
        [[nodiscard]] const uint64_t* GetVersionCounter() const {
            return &_version;
        }

        /// @p text with every `{name}` replaced by the value of the variable; `{{` and `}}` become one brace. An unclosed `{` stays as it is
        [[nodiscard]] String Expand(StringView text) const;

        /// The same into @p out, which is cleared and keeps its capacity, so a label whose text changes again and again allocates nothing after the first long text.
        /// @p text must not point into @p out
        void Expand(StringView text, String& out) const;

        /// True when Expand() could change @p text, so a label skips the work for a plain text
        [[nodiscard]] static bool HasPlaceholders(StringView text);

    private:
        UnorderedPoolMap<String> _values;
        UnorderedPoolMap<bool> _published;
        uint64_t _version = 0;
    };

}  // namespace BECore
