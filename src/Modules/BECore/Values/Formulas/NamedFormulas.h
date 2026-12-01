#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>

namespace BECore {

    /// The most formulas a set holds: hostile content cannot grow the lookups of a compile or the chain of names a formula reads
    inline constexpr size_t kMaxNamedFormulas = 64;

    struct NamedFormula {
        String name;
        String expr;
    };

    /**
     * @brief Formulas that have a name, which other formulas read by that bare name (`CompileOptions::formulas`, `CheckNamedFormulas`)
     *
     * The set holds names and texts only: a text is parsed and checked by the compile that reads it, against the declaration of that compile, so a set is no part of a program
     * and may die after the compile. A name may name a formula read later in the set or declared after its reader.
     */
    class NamedFormulas {
    public:
        /// Refuses a name that is not exactly one name of a formula's text (no dot, no space, not `true` or `false`), a name the set has and one beyond `kMaxNamedFormulas`;
        /// a refusal leaves the set as it was. @p expr is not looked at
        [[nodiscard]] std::expected<void, String> Add(StringView name, StringView expr);

        /// The formula of @p name, null when there is none; the pointer is into `Entries()` and lives until the next `Add`
        [[nodiscard]] const NamedFormula* Find(StringView name) const;

        /// In the order they were added
        [[nodiscard]] Span<const NamedFormula> Entries() const {
            return Span<const NamedFormula>(_entries.data(), _entries.size());
        }

    private:
        Vector<NamedFormula> _entries;
    };

}  // namespace BECore
