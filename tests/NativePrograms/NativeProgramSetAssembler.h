#pragma once

#include <BECore/Values/Programs/Program.h>
#include <BECore/Values/Programs/ProgramBuilder.h>
#include <algorithm>

namespace BECore::Tests {

    /// Assembles one program: registers are taken in order and, apart from those a set releases, never given back, so the numbers in the code are the order of the calls
    class ProgramAssembler {
    public:
        explicit ProgramAssembler(String name) : _name(std::move(name)) {}

        [[nodiscard]] uint8_t Acquire() {
            return _builder.AcquireRegister().value_or(0);
        }

        [[nodiscard]] ProgramBuilder& Builder() {
            return _builder;
        }

        /// Interns the program with its result in @p resultRegister and appends it to @p programs unless it is there already
        std::expected<void, String> Finish(ProgramType resultType, uint8_t resultRegister, Vector<ProgramId>& programs) {
            auto program = _builder.Finish(resultType, resultRegister, PoolString::Intern(_name));
            if (!program.has_value()) {
                return std::unexpected(Format("{}: {}", _name, program.error().message));
            }
            const Optional<ProgramId> id = ProgramPool::Intern(std::move(*program));
            if (!id.has_value()) {
                return std::unexpected(Format("{}: the program pool is full", _name));
            }
            if (std::find(programs.begin(), programs.end(), *id) == programs.end()) {
                programs.push_back(*id);
            }
            return {};
        }

    private:
        String _name;
        ProgramBuilder _builder;
    };

    /// The first error of a run of steps: a set with a hole would generate a file that quietly lacks it
    class Steps {
    public:
        void Add(std::expected<void, String> result) {
            if (!result.has_value() && _error.empty()) {
                _error = std::move(result.error());
            }
        }

        [[nodiscard]] std::expected<void, String> Result() {
            if (!_error.empty()) {
                return std::unexpected(std::move(_error));
            }
            return {};
        }

    private:
        String _error;
    };

}  // namespace BECore::Tests
