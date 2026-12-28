#pragma once

#include <BECore/Values/Programs/Components.h>
#include <BECore/Values/Programs/ExprChecker.h>
#include <BECore/Values/Programs/ExprFunctions.h>

// Private to the checker: the words of its refusals and the questions it asks about types and operations

namespace BECore {

    namespace ExprImpl {

        std::unexpected<ProgramError> Refuse(uint32_t column, String message);

        template <typename T>
        RegisterImage ImageOf(T value) {
            RegisterImage image{};
            std::memcpy(image.bytes.data(), &value, sizeof(T));
            return image;
        }

        /// The type a descriptor stands for: a program type, or an enum with its own descriptor
        Optional<ExprType> ProgramTypeFor(const TypeDesc& type);

        /// `a, b or c`
        String JoinWithOr(const Vector<String>& words);

        String JoinTypes(const Vector<ProgramType>& types);

        Vector<ProgramType> AllTypes();

        /// The types a formula can have: the program types and the types a game registered
        String ListFormulaTypes();

        /// The types an operation has a row for, as a message lists them
        String TypesWith(ProgramOperation operation);

        /// The pairs of different types an operation has a row for, as a message lists them (`; mixed pairs: vec3 * float, ...`); empty when it has none
        String MixedPairsOf(ProgramOperation operation);

        /// Whether the type is an operand of the operation in any row, same-type or mixed
        bool TakesPartIn(ProgramOperation operation, ProgramType type);

        /// The scalar a vector is scaled by, the type a literal beside the vector takes in `*` and `/`
        Optional<ProgramType> ScalarOfVector(ProgramType type);

        /// The types that have components, as the message of a component of another type lists them
        String TypesWithComponents();

        String JoinComponentNames(const ComponentSet& set);

        /// A type as a message names it: `float`, `vec3`, `enum {Fire, Water}`, the name a game registered a type under
        String DescribeExprType(const ExprType& type);

        /// `an int`, `a float`, `an enum {Fire}`: the type with its article
        String Typed(const ExprType& type);

        String SignaturesOf(const Vector<DomainOperationId>& operations);

        String JoinNames(const Vector<String>& names);

        /// What a value of a registered type can be given to, as a message lists it: the operators it has and the operations that take it
        String DomainTypeHas(DomainTypeId id);

        /// A type of a field or an expected type as a message names it
        String DescribeDescriptor(const TypeDesc& type);

        /// How a conversion is written: the function that makes the type
        String ConvertHint(const ExprType& from, const ExprType& to);

        /// The names of the functions, `at` and `ByLevel` included, as a message lists them
        Vector<String> FunctionNames();

        bool IsComparison(ProgramOperation operation);

        bool IsArithmetic(ProgramOperation operation);

        bool IsLogic(ProgramOperation operation);

    }  // namespace ExprImpl

}  // namespace BECore
