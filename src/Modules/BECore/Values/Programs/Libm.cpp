#include "Libm.h"

#include <cmath>

namespace BECore::Libm {

    float Pow(float base, float exponent) {
        return std::pow(base, exponent);
    }

    double Pow(double base, double exponent) {
        return std::pow(base, exponent);
    }

    float Exp(float x) {
        return std::exp(x);
    }

    double Exp(double x) {
        return std::exp(x);
    }

    float Log(float x) {
        return std::log(x);
    }

    double Log(double x) {
        return std::log(x);
    }

    float Log10(float x) {
        return std::log10(x);
    }

    double Log10(double x) {
        return std::log10(x);
    }

    float Sin(float x) {
        return std::sin(x);
    }

    double Sin(double x) {
        return std::sin(x);
    }

    float Cos(float x) {
        return std::cos(x);
    }

    double Cos(double x) {
        return std::cos(x);
    }

    float Tan(float x) {
        return std::tan(x);
    }

    double Tan(double x) {
        return std::tan(x);
    }

    float Asin(float x) {
        return std::asin(x);
    }

    double Asin(double x) {
        return std::asin(x);
    }

    float Acos(float x) {
        return std::acos(x);
    }

    double Acos(double x) {
        return std::acos(x);
    }

    float Atan(float x) {
        return std::atan(x);
    }

    double Atan(double x) {
        return std::atan(x);
    }

    float Atan2(float y, float x) {
        return std::atan2(y, x);
    }

    double Atan2(double y, double x) {
        return std::atan2(y, x);
    }

}  // namespace BECore::Libm
