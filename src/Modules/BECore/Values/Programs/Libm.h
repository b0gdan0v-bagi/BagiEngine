#pragma once

/**
 * The transcendental functions behind the kernels, each the platform libm's. Out of line on purpose: inlined into generated code, the compiler may fold one
 * of a constant or rewrite it (`pow(2, x)` into `exp2`, `sin` with `cos` into one call) and give other bits than the interpreter (`Native/CLAUDE.md`).
 */
namespace BECore::Libm {

    [[nodiscard]] float Pow(float base, float exponent);
    [[nodiscard]] double Pow(double base, double exponent);
    [[nodiscard]] float Exp(float x);
    [[nodiscard]] double Exp(double x);
    [[nodiscard]] float Log(float x);
    [[nodiscard]] double Log(double x);
    [[nodiscard]] float Log10(float x);
    [[nodiscard]] double Log10(double x);
    [[nodiscard]] float Sin(float x);
    [[nodiscard]] double Sin(double x);
    [[nodiscard]] float Cos(float x);
    [[nodiscard]] double Cos(double x);
    [[nodiscard]] float Tan(float x);
    [[nodiscard]] double Tan(double x);
    [[nodiscard]] float Asin(float x);
    [[nodiscard]] double Asin(double x);
    [[nodiscard]] float Acos(float x);
    [[nodiscard]] double Acos(double x);
    [[nodiscard]] float Atan(float x);
    [[nodiscard]] double Atan(double x);
    [[nodiscard]] float Atan2(float y, float x);
    [[nodiscard]] double Atan2(double y, double x);

}  // namespace BECore::Libm
