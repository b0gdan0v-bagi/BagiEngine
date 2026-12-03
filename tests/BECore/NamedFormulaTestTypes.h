#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Effects/EffectScript.h>
#include <BECore/Values/Formulas/NamedFormulas.h>
#include <BECore/Values/Value.h>
#include <cstdint>

namespace BECore::NamedFormulaData {

    // Documents that declare named formulas, to load them from content. The .gen.hpp of this header is included in NamedFormulaLoadTest.cpp only; a type is found by its simple
    // name, so the names are unique among all test headers.

    struct NamedFormulaTotal {
        BE_CLASS(NamedFormulaTotal)

        BE_REFLECT_FIELD int32_t raw = 0;
        BE_REFLECT_FIELD int32_t cap = 0;
        BE_REFLECT_FIELD int32_t result = 0;
    };

    /// The defaults are not what the tests load
    struct NamedFormulaDocument {
        BE_CLASS(NamedFormulaDocument)

        BE_REFLECT_FIELD ContextDecl context;
        BE_REFLECT_FIELD NamedFormulas formulas;
        BE_REFLECT_FIELD Value<int32_t> score = -1;
        BE_REFLECT_FIELD Value<int32_t> repeated = -1;
    };

    /// The mistake a document type can make: the formulas are read before what they are checked against
    struct NamedFormulaEarlyDocument {
        BE_CLASS(NamedFormulaEarlyDocument)

        BE_REFLECT_FIELD NamedFormulas formulas;
        BE_REFLECT_FIELD ContextDecl context;
        BE_REFLECT_FIELD Value<int32_t> score = -1;
    };

    struct NamedFormulaScriptDocument {
        BE_CLASS(NamedFormulaScriptDocument)

        BE_REFLECT_FIELD ContextDecl context;
        BE_REFLECT_FIELD NamedFormulas formulas;
        BE_REFLECT_FIELD EffectScript onScore;
    };

}  // namespace BECore::NamedFormulaData
