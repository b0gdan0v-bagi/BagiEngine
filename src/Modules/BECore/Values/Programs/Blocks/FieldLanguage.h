#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Values/Programs/CompileOptions.h>
#include <BECore/Values/Units/Dimension.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// What a value of a field formula is. The order of the components: a vector x y z; a symmetric tensor xx yy zz yz xz xy (the Voigt order);
    /// a matrix row by row, xx xy xz yx yy yz zx zy zz
    CORE_ENUM(FieldShape, uint8_t, Scalar, Vector, SymTensor, Matrix)

    inline constexpr size_t kMaxFieldComponents = 9;

    [[nodiscard]] constexpr size_t ComponentCount(FieldShape shape) {
        switch (shape) {
            case FieldShape::Scalar:
                return 1;
            case FieldShape::Vector:
                return 3;
            case FieldShape::SymTensor:
                return 6;
            case FieldShape::Matrix:
                return kMaxFieldComponents;
        }
        return 0;
    }

    /// A stored array a formula reads by name
    struct FieldVariable {
        StringView name;
        FieldShape shape = FieldShape::Scalar;
        /// The unit of the data, which is in SI
        Dimension dimension{};
    };

    /// A quantity the host computes in C++ from a stored field: `name(argument)`, where argument is the name of a variable, and `name()` when it
    /// is empty
    struct FieldOperator {
        StringView name;
        StringView argument;
        FieldShape shape = FieldShape::Scalar;
        /// The unit of what the host computes, in SI
        Dimension dimension{};
    };

    /**
     * What a field formula may name. The names are read while a formula compiles, never kept; a compiled program knows a variable and an operator
     * by their places in these lists (FieldSource).
     */
    struct FieldLanguage {
        Span<const FieldVariable> variables;
        Span<const FieldOperator> operators;
        Span<const CompileConstant> constants;
    };

    CORE_ENUM(FieldSourceKind, uint8_t, Variable, Operator)

    /// An array of the host's that a program reads: a variable or an operator of its language
    struct FieldSource {
        FieldSourceKind kind = FieldSourceKind::Variable;
        /// The place in FieldLanguage::variables or FieldLanguage::operators
        uint16_t index = 0;

        [[nodiscard]] bool operator==(const FieldSource&) const = default;
    };

}  // namespace BECore
