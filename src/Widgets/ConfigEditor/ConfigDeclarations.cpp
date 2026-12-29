#include "ConfigDeclarations.h"

#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Formulas/NamedFormulas.h>
#include <BECore/Values/Programs/ExprChecker.h>
#include <BECore/Values/ValueLinkScope.h>

namespace BECore::ConfigDeclarations {

    namespace {

        bool IsContext(const FieldDesc& field) {
            return SameType(*field.type, DescribeType<ContextDecl>());
        }

        bool IsFormulas(const FieldDesc& field) {
            return SameType(*field.type, DescribeType<NamedFormulas>());
        }

        /// What `FieldDesc::save` and `address` of @p field take: the part of @p object that declares the field
        void* OwnerOf(const TypedRef& object, const FieldRef& field) {
            return static_cast<char*>(object.object) + field.offset - field.field->offset;
        }

        template <typename T>
        T& ValueOf(const TypedRef& object, const FieldRef& field) {
            return *static_cast<T*>(field.field->address(OwnerOf(object, field)));
        }

    }  // namespace

    bool IsDeclaration(const FieldDesc& field) {
        return IsContext(field) || IsFormulas(field);
    }

    void ForEach(const TypedRef& object, const FieldRef& field, FunctionRef<void(StringView name, StringView text)> emit) {
        if (IsContext(*field.field)) {
            for (const ContextLevel& level : ValueOf<ContextDecl>(object, field).Levels()) {
                emit(StringView(level.name), level.type->Name());
            }
            return;
        }
        for (const NamedFormula& formula : ValueOf<NamedFormulas>(object, field).Entries()) {
            emit(StringView(formula.name), StringView(formula.expr));
        }
    }

    std::expected<void, String> Read(const TypedRef& object, const FieldRef& field, JsonView value) {
        const bool context = IsContext(*field.field);
        if (!value.IsObject()) {
            return std::unexpected(String(context ? "takes an object of level to type" : "takes an object of name to expression"));
        }
        ContextDecl levels;
        NamedFormulas formulas;
        for (const JsonMember member : value.Members()) {
            String name;
            member.key.ReadText(name);
            String text;
            if (!member.value.ReadText(text)) {
                return std::unexpected(Format("'{}' takes a string", name));
            }
            if (context) {
                if (const auto added = levels.Add(name, text); !added) {
                    return std::unexpected(added.error().message);
                }
            } else if (auto added = formulas.Add(name, text); !added) {
                return added;
            }
        }
        if (context) {
            ValueOf<ContextDecl>(object, field) = levels;
        } else {
            ValueOf<NamedFormulas>(object, field) = std::move(formulas);
        }
        return {};
    }

    std::expected<void, String> Check(const TypedRef& object, const FieldRef& field, const TypedRef& replacement) {
        const ContextDecl* context = nullptr;
        const NamedFormulas* formulas = nullptr;
        for (const FieldRef& candidate : TypeRegistry::GetInstance().AllFields(*object.type)) {
            const TypedRef& holder = candidate.field == field.field ? replacement : object;
            if (IsContext(*candidate.field)) {
                context = &ValueOf<ContextDecl>(holder, candidate);
            } else if (IsFormulas(*candidate.field)) {
                formulas = &ValueOf<NamedFormulas>(holder, candidate);
            }
        }
        if (formulas == nullptr || formulas->Entries().empty()) {
            return {};
        }
        if (context == nullptr || context->Size() == 0) {
            return std::unexpected(String("the formulas need a context with at least one level"));
        }
        if (const auto checked = CheckNamedFormulas(*formulas, *context); !checked) {
            return std::unexpected(checked.error().message);
        }
        return {};
    }

    std::expected<void, String> Declare(const TypedRef& object) {
        for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(*object.type)) {
            std::expected<void, String> declared;
            if (IsContext(*field.field)) {
                if (const ContextDecl& context = ValueOf<ContextDecl>(object, field); context.Size() != 0) {
                    declared = ValueLinkScope::Declare(context);
                }
            } else if (IsFormulas(*field.field)) {
                if (const NamedFormulas& formulas = ValueOf<NamedFormulas>(object, field); !formulas.Entries().empty()) {
                    declared = ValueLinkScope::DeclareFormulas(formulas);
                }
            }
            if (!declared) {
                return declared;
            }
        }
        return {};
    }

    void WriteInto(const TypedRef& object, pugi::xml_node node, const FieldDesc* replaced, const TypedRef& replacement) {
        for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(*object.type)) {
            if (!IsDeclaration(*field.field)) {
                continue;
            }
            const String name(field.field->name);
            while (node.remove_child(name.c_str())) {
            }
            XmlSerializer written;
            field.field->save(OwnerOf(field.field == replaced ? replacement : object, field), written);
            for (const pugi::xml_node child : written.GetRootNode().children()) {
                node.append_copy(child);
            }
        }
    }

}  // namespace BECore::ConfigDeclarations
