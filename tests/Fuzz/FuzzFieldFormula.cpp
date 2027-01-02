#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Programs/Blocks/FieldCompiler.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        constexpr FieldVariable kVariables[] = {{"m", FieldShape::Vector, Dimension{}}, {"u", FieldShape::Vector}, {"K", FieldShape::Scalar, Dimension::Of(-1, 1, -2)},
                                                {"e", FieldShape::SymTensor},           {"T", FieldShape::Matrix}, {"t", FieldShape::Scalar, Dimension::Of(0, 0, 1)}};
        constexpr FieldOperator kOperators[] = {{"strain", "", FieldShape::SymTensor}, {"grad", "m", FieldShape::Matrix, Dimension::Of(-1)}};
        constexpr FieldSource kDerivatives[] = {{FieldSourceKind::Variable, 0}, {FieldSourceKind::Operator, 0}, {FieldSourceKind::Operator, 1}};

        /// A program that compiled runs on one cell, every source the same numbers
        void RunOneCell(const FieldProgram& program) {
            constexpr double kData[kMaxFieldComponents] = {0.5, -1.0, 2.0, 0.0, 1.5, -0.5, 3.0, 0.25, -2.0};
            const FieldBinding binding{kData, 0, nullptr};
            const FieldBinding variables[] = {binding, binding, binding, binding, binding, binding};
            const FieldBinding operators[] = {binding, binding};
            const size_t cells[] = {0};
            ScratchScope scope;
            FieldFrame frame(program, scope, 1);
            frame.Run({.variables = variables, .operators = operators}, cells);
        }

    }  // namespace

    void FuzzFieldFormula(const uint8_t* data, size_t size) {
        const StringView text(reinterpret_cast<const char*>(data), size);
        const CompileConstant constants[] = {{"mu0", 1.25663706212e-6}};
        const FieldLanguage language{.variables = kVariables, .operators = kOperators, .constants = constants};
        const FieldRequest requests[] = {
            {.text = text},
            {.text = text, .result = FieldShape::Vector},
            {.text = text, .derivatives = kDerivatives},
            {.text = text, .dimension = Dimension::Of(-1, 1, -2)},
        };
        for (const FieldRequest& request : requests) {
            const auto program = CompileField(language, request);
            if (!program.has_value()) {
                FUZZ_CHECK(!program.error().message.empty());
                FUZZ_CHECK(program.error().column <= text.size() + 1);
                continue;
            }
            RunOneCell(*program);
        }
    }

}  // namespace BECore::Fuzz
