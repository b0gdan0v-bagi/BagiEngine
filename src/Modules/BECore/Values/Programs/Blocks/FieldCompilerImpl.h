#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Programs/Blocks/BlockGraph.h>
#include <BECore/Values/Programs/Blocks/FieldLanguage.h>
#include <BECore/Values/Programs/Blocks/FieldProgram.h>
#include <BECore/Values/Programs/ExprAst.h>
#include <BECore/Values/Programs/Program.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// The typer of CompileField, shared by the files that implement it
namespace BECore::FieldTyping {

    inline constexpr size_t kAxes = 3;

    /// A typed node of a formula: the nodes of its components in the graph
    struct Part {
        /// A bool is a scalar of 0 or 1
        bool isBool = false;
        FieldShape shape = FieldShape::Scalar;
        Array<BlockNodeId, kMaxFieldComponents> nodes{};

        [[nodiscard]] bool IsNumber() const {
            return !isBool && shape == FieldShape::Scalar;
        }

        [[nodiscard]] size_t Components() const {
            return ComponentCount(shape);
        }

        /// The node that takes part in the component @p component of an operation: a number serves every one
        [[nodiscard]] BlockNodeId At(size_t component) const {
            return nodes[shape == FieldShape::Scalar ? 0 : component];
        }
    };

    using PartResult = std::expected<Part, ProgramError>;

    [[nodiscard]] std::unexpected<ProgramError> Fail(const ExprNode& at, String message);

    /// The part as a message names it: "a number", "a vector"
    [[nodiscard]] StringView Described(const Part& part);

    [[nodiscard]] Part Number(BlockNodeId node);
    [[nodiscard]] Part Boolean(BlockNodeId node);

    /// Whether @p name is a function of the language, which no variable, constant or operator may be called
    [[nodiscard]] bool IsFieldFunction(StringView name);

    /**
     * Types a parsed formula and builds its components in a graph. The input `i` of the graph is `inputs[i]`. Its lists are on the scratch arena,
     * as the tree is.
     */
    class Typer {
    public:
        Typer(const ExprAst& ast, const FieldLanguage& language, BlockGraph& graph);

        /// The part of the root. The operands of a node of the tree are earlier nodes, so one pass in order types them first
        [[nodiscard]] PartResult Run();

        [[nodiscard]] Span<const FieldInput> Inputs() const {
            return {_inputs.data(), _inputs.size()};
        }

    private:
        [[nodiscard]] PartResult Type(const ExprNode& node);
        [[nodiscard]] PartResult Name(const ExprNode& node);
        [[nodiscard]] Optional<Part> Lookup(StringView name);
        /// The component of @p base that @p member names, at the column @p column of the dot
        [[nodiscard]] PartResult Component(const Part& base, StringView member, uint32_t column);
        [[nodiscard]] PartResult Unary(const ExprNode& node);
        [[nodiscard]] PartResult Binary(const ExprNode& node);
        /// `+ - * /`, whose operands are no bools
        [[nodiscard]] PartResult Arithmetic(const ExprNode& node, const Part& left, const Part& right);
        /// The operation on two parts component by component, a number serving every component of the other
        [[nodiscard]] Part Componentwise(BlockOp op, const Part& left, const Part& right);

        // FieldCompilerCalls.cpp
        [[nodiscard]] PartResult Call(const ExprNode& node);
        [[nodiscard]] Part Dot(const Part& first, const Part& second);
        [[nodiscard]] Part Cross(const Part& first, const Part& second);
        [[nodiscard]] Part Normalize(const Part& vector);
        /// `pow` with a literal integer exponent as multiplications, any other as the operation
        [[nodiscard]] Part Power(const Part& base, const Part& exponent, const ExprNode& exponentNode);

        const ExprAst& _ast;
        const FieldLanguage& _language;
        BlockGraph& _graph;
        ArenaVector<Part> _parts;
        ArenaVector<FieldInput> _inputs;
        /// The place in _inputs of the first component of each variable
        ArenaVector<uint32_t> _variableInputs;
    };

}  // namespace BECore::FieldTyping
