#include "NamedFormulasAccessor.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Values/Programs/ExprChecker.h>
#include <BECore/Values/ValueLinkScope.h>

namespace BECore::Ser {

    namespace {

        constexpr StringView kFormulaElement = "formula";
        constexpr StringView kFormulaNameKey = "name";
        constexpr StringView kFormulaExprKey = "expr";

        /// Adds the entry of the open element to @p loaded; the refusal is reported under the key it is about
        bool ReadFormula(IDeserializer& d, NamedFormulas& loaded) {
            String name;
            String expr;
            d.ReadAttribute(kFormulaNameKey, name);
            if (!d.ReadAttribute(kFormulaExprKey, expr)) {
                // A key that is there and failed to read was reported by the reader
                if (!d.HasKey(kFormulaExprKey)) {
                    d.ReportError(kFormulaExprKey, ValueLinkScope::AtDocument(Format("the named formula '{}' needs its text in 'expr'", name)));
                }
                return false;
            }
            if (const auto added = loaded.Add(name, expr); !added.has_value()) {
                d.ReportError(kFormulaNameKey, ValueLinkScope::AtDocumentWithin(added.error()));
                return false;
            }
            return true;
        }

    }  // namespace

    void DataAccessor<NamedFormulas>::Save(ISerializer& s, const NamedFormulas& formulas, StringView key) {
        size_t count = formulas.Entries().size();
        if (count == 0 || !s.BeginArray(key, kFormulaElement, count)) {
            return;
        }
        for (const NamedFormula& formula : formulas.Entries()) {
            if (s.BeginArrayElement()) {
                s.WriteAttribute(kFormulaNameKey, StringView(formula.name));
                s.WriteAttribute(kFormulaExprKey, StringView(formula.expr));
                s.EndArrayElement();
            }
        }
        s.EndArray();
    }

    bool DataAccessor<NamedFormulas>::Load(IDeserializer& d, NamedFormulas& formulas, StringView key) {
        size_t count = 0;
        if (!d.BeginArray(key, kFormulaElement, count)) {
            return false;
        }
        NamedFormulas loaded;
        bool complete = true;
        for (size_t i = 0; i < count; ++i) {
            if (!d.BeginArrayElement()) {
                complete = false;
                continue;
            }
            complete = ReadFormula(d, loaded) && complete;
            d.EndArrayElement();
        }
        d.EndArray();
        if (!complete) {
            return false;
        }

        const ContextDecl* declaration = ValueLinkScope::Current();
        if (declaration == nullptr) {
            d.ReportError(key, ValueLinkScope::AtDocument("No context is declared where these formulas are read: <context> comes before <formulas>, in an open link scope"));
            return false;
        }
        CompileOptions options;
        options.tables = ValueLinkScope::Tables();
        if (const auto checked = CheckNamedFormulas(loaded, *declaration, options); !checked.has_value()) {
            d.ReportError(key, ValueLinkScope::AtDocumentWithin(checked.error().message));
            return false;
        }
        if (const auto declared = ValueLinkScope::DeclareFormulas(loaded); !declared.has_value()) {
            d.ReportError(key, declared.error());
            return false;
        }
        formulas = loaded;
        return true;
    }

}  // namespace BECore::Ser
