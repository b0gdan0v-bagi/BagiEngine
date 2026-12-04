#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Formulas/NamedFormulas.h>

namespace BECore {

    /// A rule of a bindings document as written: a delivery of `on` calls `call` with `args` when `when` holds (`Bindings/CLAUDE.md`, "The format")
    struct BindingRule {
        BE_CLASS(BindingRule)

        /// How a message names the rule; it may be left out, and no two rules share one
        BE_REFLECT_FIELD PoolString id;
        /// The name of a global event type, or `level[.path].member` for an event of an object
        BE_REFLECT_FIELD String on;
        /// A `bool` formula; empty always holds
        BE_REFLECT_FIELD String when;
        /// `level[.path].Method`
        BE_REFLECT_FIELD String call;
        /// One expression per parameter of the method, separated by commas
        BE_REFLECT_FIELD String args;
    };

    /// A bindings document as written; `LinkBindings` checks it and resolves its names
    struct BindingsDocument {
        BE_CLASS(BindingsDocument)

        // The order of the fields is the order of a load: the formulas are checked against the context that was read before them
        BE_REFLECT_FIELD ContextDecl context;
        BE_REFLECT_FIELD NamedFormulas formulas;
        BE_REFLECT_FIELD Vector<BindingRule> bindings;
    };

}  // namespace BECore
