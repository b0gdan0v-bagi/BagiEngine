#pragma once

#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Values/Formulas/NamedFormulas.h>

namespace BECore::Ser {

    /**
     * @brief A `NamedFormulas` is the `<formulas>` element of a document: `<formulas><formula name="capped" expr="min(total.raw, total.cap)"/></formulas>`, the formulas the values
     *        and scripts read after it may name
     *
     * Every format reads and writes the list; `Save` writes nothing for an empty set. A load reads every entry, checks them all against the declaration of the link scope with its
     * tables (`CheckNamedFormulas`), read or not, and gives the set to the innermost `ValueLinkScope` (`DeclareFormulas`), which keeps a copy: so a document type declares the
     * formulas in a field placed after its `<context>` and **before** its `Value` fields. A refusal of an entry is reported under its `name` or `expr`, one of the set (a formula that
     * does not check, no declared context, a second element in the scope) under the field, and either installs nothing: the field and the scope stay as they were.
     */
    template <>
    struct DataAccessor<NamedFormulas> {
        static void Save(ISerializer& s, const NamedFormulas& formulas, StringView key);
        static bool Load(IDeserializer& d, NamedFormulas& formulas, StringView key);
    };

}  // namespace BECore::Ser
