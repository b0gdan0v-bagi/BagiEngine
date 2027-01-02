#include <BECore/Math/Vec3d.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Programs/Blocks/FieldCompiler.h>
#include <Common/AllocCheck.h>
#include <TaskSystem/ParallelFor.h>
#include <TaskSystem/ThreadPool.h>
#include <bit>
#include <cmath>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr FieldVariable kVariables[] = {{"m", FieldShape::Vector},  {"u", FieldShape::Vector},  {"K1", FieldShape::Scalar},
                                                {"c1", FieldShape::Vector}, {"c2", FieldShape::Vector}, {"t", FieldShape::Scalar}};
        constexpr CompileConstant kConstants[] = {{"f", 3.0}, {"tau", 0.25}};
        constexpr FieldLanguage kLanguage{.variables = kVariables, .constants = kConstants};

        constexpr FieldSource kM{FieldSourceKind::Variable, 0};
        constexpr FieldSource kU{FieldSourceKind::Variable, 1};
        constexpr FieldSource kK1{FieldSourceKind::Variable, 2};
        constexpr FieldSource kTime{FieldSourceKind::Variable, 5};

        constexpr double kMu0 = 4e-7 * std::numbers::pi;
        constexpr double kMs = 8e5;

        constexpr StringView kUniaxial = "-K1 * pow(dot(m, u), 2)";
        constexpr StringView kCubic = "K1 * (pow(dot(m, c1) * dot(m, c2), 2) + pow(dot(m, c2) * dot(m, cross(c1, c2)), 2) + pow(dot(m, cross(c1, c2)) * dot(m, c1), 2))";

        [[nodiscard]] Optional<FieldProgram> Compile(StringView text, Span<const FieldSource> derivatives) {
            std::expected<FieldProgram, ProgramError> program = CompileField(kLanguage, {.text = text, .derivatives = derivatives});
            if (!program.has_value()) {
                ADD_FAILURE() << text.data() << ": " << program.error().message.data();
                return {};
            }
            return std::move(*program);
        }

        /// A magnet of two materials, whose cells name theirs by a region: K1 of both signs, each with an axis of its own
        struct Magnet {
            Vector<Vec3d> m;
            Vector<uint32_t> regions;
            double k1[2] = {5e5, -3e4};
            Vec3d axes[2] = {Vec3d{1.0, 2.0, -2.0}.Normalized(), Vec3d{-3.0, 0.0, 4.0}.Normalized()};

            explicit Magnet(size_t cells) {
                for (size_t i = 0; i < cells; ++i) {
                    const double angle = static_cast<double>(i) * 0.37;
                    m.push_back(Vec3d{std::cos(angle), std::sin(angle * 1.3), std::cos(angle * 0.7)}.Normalized());
                    regions.push_back(static_cast<uint32_t>((i / 3) % 2));
                }
            }

            /// The bindings of m, u and K1, in the places of the language; the caller keeps the array
            [[nodiscard]] Array<FieldBinding, 3> Variables() const {
                return {{{&m[0].x, sizeof(Vec3d) / sizeof(double), nullptr}, {&axes[0].x, sizeof(Vec3d) / sizeof(double), regions.data()}, {k1, 1, regions.data()}}};
            }
        };

        /// What the uniaxial program gives for every cell of a magnet
        struct Result {
            Vector<double> energy;
            Vector<Vec3d> field;
        };

        /// Runs the energy and the field of @p magnet on @p pool, a frame per chunk with blocks of @p blockCells
        [[nodiscard]] Result Solve(const FieldProgram& program, const Magnet& magnet, ThreadPool& pool, size_t blockCells) {
            const size_t count = magnet.m.size();
            Result result{Vector<double>(count, 0.0), Vector<Vec3d>(count)};
            const Array<FieldBinding, 3> variables = magnet.Variables();
            ParallelFor(pool, count, 16, [&](size_t begin, size_t end) {
                ScratchScope scope;
                FieldFrame frame(program, scope, blockCells);
                size_t* const cells = scope.Allocate<size_t>(blockCells);
                for (size_t first = begin; first < end; first += blockCells) {
                    const size_t size = std::min(blockCells, end - first);
                    for (size_t i = 0; i < size; ++i) {
                        cells[i] = first + i;
                    }
                    frame.Run({.variables = {variables.data(), variables.size()}}, {cells, size});
                    for (size_t i = 0; i < size; ++i) {
                        result.energy[first + i] = frame.Value(0)[i];
                        const Vec3d slope{frame.Derivative(0, 0)[i], frame.Derivative(0, 1)[i], frame.Derivative(0, 2)[i]};
                        result.field[first + i] = slope * (-1.0 / (kMu0 * kMs));
                    }
                }
            });
            return result;
        }

        /// Every component of the value and the derivatives of one cell; @p values are the language's variables in their order, components in a row
        [[nodiscard]] Vector<double> Evaluate(const FieldProgram& program, Span<const double> values) {
            const FieldBinding variables[] = {{&values[0], 0, nullptr}, {&values[3], 0, nullptr},  {&values[6], 0, nullptr},
                                              {&values[7], 0, nullptr}, {&values[10], 0, nullptr}, {&values[13], 0, nullptr}};
            const size_t cells[] = {0};
            ScratchScope scope;
            FieldFrame frame(program, scope, 1);
            frame.Run({.variables = variables}, cells);
            Vector<double> result{frame.Value(0)[0]};
            for (size_t request = 0; request < program.DerivativeCount(); ++request) {
                for (size_t component = 0; component < ComponentCount(program.DerivativeShape(request)); ++component) {
                    result.push_back(frame.Derivative(request, component)[0]);
                }
            }
            return result;
        }

        /// m, u, K1, c1, c2 (an orthonormal pair) and t
        constexpr Array<double, 14> kCell{0.6, -0.48, 0.64, 0.0, 0.6, 0.8, -2.5, 0.36, 0.48, -0.8, -0.8, 0.6, 0.0, 0.1};

        constexpr size_t kCellK1 = 6;
        constexpr size_t kCellTime = 13;

        /// The central difference of the value by the value at the place @p place of @p values
        [[nodiscard]] double Difference(const FieldProgram& program, Array<double, 14> values, size_t place) {
            constexpr double kStep = 1e-6;
            const double at = values[place];
            values[place] = at + kStep;
            const double above = Evaluate(program, values)[0];
            values[place] = at - kStep;
            return (above - Evaluate(program, values)[0]) / (2.0 * kStep);
        }

    }  // namespace

    TEST(FieldDerivativeTest, AUniaxialAnisotropyGivesItsEnergyAndField) {
        const FieldSource derivatives[] = {kM};
        const Optional<FieldProgram> program = Compile(kUniaxial, derivatives);
        ASSERT_TRUE(program.has_value());
        const Magnet magnet(40);

        ThreadPool pool(ThreadPool::InlineTag{});
        const Result result = Solve(*program, magnet, pool, kDefaultBlockCells);
        pool.Shutdown();

        for (size_t cell = 0; cell < magnet.m.size(); ++cell) {
            const double k1 = magnet.k1[magnet.regions[cell]];
            const Vec3d u = magnet.axes[magnet.regions[cell]];
            const double along = magnet.m[cell].x * u.x + magnet.m[cell].y * u.y + magnet.m[cell].z * u.z;
            const Vec3d field = u * (2.0 * k1 * along / (kMu0 * kMs));
            const double tolerance = 1e-12 * std::abs(k1) / (kMu0 * kMs);
            EXPECT_NEAR(result.energy[cell], -k1 * along * along, 1e-12 * std::abs(k1)) << "cell " << cell;
            EXPECT_NEAR(result.field[cell].x, field.x, tolerance) << "cell " << cell;
            EXPECT_NEAR(result.field[cell].y, field.y, tolerance) << "cell " << cell;
            EXPECT_NEAR(result.field[cell].z, field.z, tolerance) << "cell " << cell;
        }
    }

    TEST(FieldDerivativeTest, ACubicAnisotropyAgreesWithCentralDifferences) {
        const FieldSource derivatives[] = {kM, kK1};
        const Optional<FieldProgram> program = Compile(kCubic, derivatives);
        ASSERT_TRUE(program.has_value());

        const Vector<double> result = Evaluate(*program, kCell);

        ASSERT_EQ(result.size(), 5u);
        for (size_t axis = 0; axis < 3; ++axis) {
            EXPECT_NEAR(result[1 + axis], Difference(*program, kCell, axis), 1e-7) << "m, axis " << axis;
        }
        EXPECT_NEAR(result[4], Difference(*program, kCell, kCellK1), 1e-7);
    }

    TEST(FieldDerivativeTest, TheDerivativeByTimeOfAWaveformIsItsRate) {
        const FieldSource derivatives[] = {kTime};
        const Optional<FieldProgram> program = Compile("sin(2 * pi * f * t) * exp(-t / tau)", derivatives);
        ASSERT_TRUE(program.has_value());

        for (const double t : {0.0, 0.05, 0.3, 1.7}) {
            Array<double, 14> values = kCell;
            values[kCellTime] = t;
            const double turn = 2.0 * std::numbers::pi * 3.0;
            const double rate = std::exp(-t / 0.25) * (turn * std::cos(turn * t) - std::sin(turn * t) / 0.25);

            EXPECT_NEAR(Evaluate(*program, values)[1], rate, 1e-12 * turn) << "t " << t;
        }
    }

    TEST(FieldDerivativeTest, ASourceTheFormulaDoesNotReadGivesZeros) {
        const FieldSource derivatives[] = {kU, kM, kM};
        const Optional<FieldProgram> program = Compile("K1 * m.y", derivatives);
        ASSERT_TRUE(program.has_value());

        const Vector<double> result = Evaluate(*program, kCell);

        const Vector<double> expected{kCell[6] * kCell[1], 0.0, 0.0, 0.0, 0.0, kCell[6], 0.0, 0.0, kCell[6], 0.0};
        EXPECT_EQ(result, expected);
        EXPECT_FALSE(program->Reads(kU));
    }

    TEST(FieldDerivativeTest, OnlyANumberHasDerivativesByTheSourcesOfTheLanguage) {
        const FieldSource byM[] = {kM};
        const std::expected<FieldProgram, ProgramError> vector = CompileField(kLanguage, {.text = "m", .result = FieldShape::Vector, .derivatives = byM});
        ASSERT_FALSE(vector.has_value());
        EXPECT_EQ(vector.error().column, 0u);
        EXPECT_NE(StringView(vector.error().message).find("a vector is asked"), StringView::npos) << vector.error().message.data();

        const FieldSource byNothing[] = {{FieldSourceKind::Operator, 0}};
        const std::expected<FieldProgram, ProgramError> unknown = CompileField(kLanguage, {.text = "K1", .derivatives = byNothing});
        ASSERT_FALSE(unknown.has_value());
        EXPECT_NE(StringView(unknown.error().message).find("of its kind"), StringView::npos) << unknown.error().message.data();
    }

    TEST(FieldDerivativeTest, NeitherTheThreadsNorTheBlockSizeChangeABit) {
        const FieldSource derivatives[] = {kM};
        const Optional<FieldProgram> program = Compile(kUniaxial, derivatives);
        ASSERT_TRUE(program.has_value());
        const Magnet magnet(3000);
        ThreadPool alone(ThreadPool::InlineTag{});
        const Result expected = Solve(*program, magnet, alone, kDefaultBlockCells);
        alone.Shutdown();

        // The caller works too, so a pool of n - 1 workers is n threads
        for (const size_t threads : {1, 2, 7}) {
            const UniquePtr<ThreadPool> pool = threads == 1 ? MakeUnique<ThreadPool>(ThreadPool::InlineTag{}) : MakeUnique<ThreadPool>(threads - 1);
            for (const size_t blockCells : {1, 7, 256, 1024}) {
                const Result result = Solve(*program, magnet, *pool, blockCells);
                size_t differing = 0;
                for (size_t cell = 0; cell < magnet.m.size(); ++cell) {
                    const auto bits = [](const Vec3d& v, double energy) {
                        return Array<uint64_t, 4>{std::bit_cast<uint64_t>(v.x), std::bit_cast<uint64_t>(v.y), std::bit_cast<uint64_t>(v.z), std::bit_cast<uint64_t>(energy)};
                    };
                    differing += bits(result.field[cell], result.energy[cell]) != bits(expected.field[cell], expected.energy[cell]) ? 1 : 0;
                }
                EXPECT_EQ(differing, 0u) << threads << " threads, blocks of " << blockCells;
            }
            pool->Shutdown();
        }
    }

    TEST(FieldDerivativeTest, AWarmArenaGivesDerivativesWithoutAllocating) {
        const FieldSource derivatives[] = {kM};
        const Optional<FieldProgram> program = Compile(kUniaxial, derivatives);
        ASSERT_TRUE(program.has_value());
        const Magnet magnet(8);
        const Array<FieldBinding, 3> variables = magnet.Variables();
        const size_t cells[] = {0, 3, 4, 7};
        const auto run = [&] {
            ScratchScope scope;
            FieldFrame frame(*program, scope);
            frame.Run({.variables = {variables.data(), variables.size()}}, cells);
            EXPECT_NE(frame.Derivative(0, 0)[3], 0.0);
        };
        run();

        ExpectNoAllocations(run);
    }

}  // namespace BECore::Tests
