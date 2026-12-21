#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4d.h>
#include <BECore/Types/Types.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace BECore {

    /**
     * @brief `Mat4` over `double`: column-major in memory, column vectors, `a * b` applies `b` first, the same conventions (`Math/CLAUDE.md`).
     *
     * A separate type, never converted implicitly: `Mat4d(m)` widens exactly, `ToFloat()` narrows and rounds. Rendering stays float, so a
     * constant buffer takes `ToFloat()`. A default-constructed matrix is the identity. Angles are radians.
     *
     * Unlike `Mat4` it has the `Serialize` templates, for a double matrix kept in a reflected field.
     */
    class Mat4d {
    public:
        static constexpr size_t kDimension = 4;
        static constexpr size_t kElementCount = kDimension * kDimension;

        constexpr Mat4d() = default;

        [[nodiscard]] static constexpr Mat4d Identity() {
            return {};
        }

        /// The four columns in order (the order of the memory)
        [[nodiscard]] static constexpr Mat4d FromColumns(const Vec4d& c0, const Vec4d& c1, const Vec4d& c2, const Vec4d& c3) {
            Mat4d result;
            result.SetColumn(0, c0);
            result.SetColumn(1, c1);
            result.SetColumn(2, c2);
            result.SetColumn(3, c3);
            return result;
        }

        constexpr explicit Mat4d(const Mat4& m) {
            for (size_t i = 0; i < kElementCount; ++i) {
                _elements[i] = static_cast<double>(m.Data()[i]);
            }
        }

        [[nodiscard]] constexpr Mat4 ToFloat() const {
            return Mat4::FromColumns(Column(0).ToFloat(), Column(1).ToFloat(), Column(2).ToFloat(), Column(3).ToFloat());
        }

        [[nodiscard]] constexpr bool operator==(const Mat4d&) const = default;

        /// The element of @p row and @p column (0 to 3)
        [[nodiscard]] constexpr double operator()(size_t row, size_t column) const {
            return _elements[column * kDimension + row];
        }

        [[nodiscard]] constexpr double& operator()(size_t row, size_t column) {
            return _elements[column * kDimension + row];
        }

        [[nodiscard]] constexpr Vec4d Column(size_t column) const {
            return {(*this)(0, column), (*this)(1, column), (*this)(2, column), (*this)(3, column)};
        }

        /// The 16 doubles in column order
        [[nodiscard]] constexpr const double* Data() const {
            return _elements;
        }

        [[nodiscard]] constexpr Mat4d operator*(const Mat4d& other) const {
            Mat4d result;
            for (size_t row = 0; row < kDimension; ++row) {
                for (size_t column = 0; column < kDimension; ++column) {
                    double sum = 0.0;
                    for (size_t k = 0; k < kDimension; ++k) {
                        sum += (*this)(row, k) * other(k, column);
                    }
                    result(row, column) = sum;
                }
            }
            return result;
        }

        [[nodiscard]] constexpr Vec4d operator*(const Vec4d& v) const {
            return {(*this)(0, 0) * v.x + (*this)(0, 1) * v.y + (*this)(0, 2) * v.z + (*this)(0, 3) * v.w, (*this)(1, 0) * v.x + (*this)(1, 1) * v.y + (*this)(1, 2) * v.z + (*this)(1, 3) * v.w,
                    (*this)(2, 0) * v.x + (*this)(2, 1) * v.y + (*this)(2, 2) * v.z + (*this)(2, 3) * v.w, (*this)(3, 0) * v.x + (*this)(3, 1) * v.y + (*this)(3, 2) * v.z + (*this)(3, 3) * v.w};
        }

        /// @p point with w = 1, divided by the resulting w (so a projection gives the point after the perspective divide; an affine matrix leaves w at 1)
        [[nodiscard]] constexpr Vec3d TransformPoint(const Vec3d& point) const {
            const Vec4d result = *this * Vec4d(point, 1.0);
            return result.w != 0.0 ? result.XYZ() / result.w : result.XYZ();
        }

        /// @p direction with w = 0: the translation does not move it
        [[nodiscard]] constexpr Vec3d TransformDirection(const Vec3d& direction) const {
            return (*this * Vec4d(direction, 0.0)).XYZ();
        }

        [[nodiscard]] constexpr Mat4d Transposed() const {
            Mat4d result;
            for (size_t row = 0; row < kDimension; ++row) {
                for (size_t column = 0; column < kDimension; ++column) {
                    result(row, column) = (*this)(column, row);
                }
            }
            return result;
        }

        /**
         * @brief The inverse (Gauss-Jordan with row pivoting), or `nullopt` for a singular matrix.
         *
         * Singular means a pivot below `kSingularTolerance` times the largest element, which is what a determinant near zero looks like
         * without depending on the overall scale of the matrix (a uniform scale of 0.01 is still invertible).
         */
        [[nodiscard]] Optional<Mat4d> Inverse() const {
            double a[kDimension][kDimension];
            double inverse[kDimension][kDimension];
            double largest = 0.0;
            for (size_t row = 0; row < kDimension; ++row) {
                for (size_t column = 0; column < kDimension; ++column) {
                    a[row][column] = (*this)(row, column);
                    inverse[row][column] = row == column ? 1.0 : 0.0;
                    largest = std::max(largest, std::abs(a[row][column]));
                }
            }
            if (largest == 0.0) {
                return std::nullopt;
            }

            for (size_t column = 0; column < kDimension; ++column) {
                size_t pivot = column;
                for (size_t row = column + 1; row < kDimension; ++row) {
                    if (std::abs(a[row][column]) > std::abs(a[pivot][column])) {
                        pivot = row;
                    }
                }
                if (std::abs(a[pivot][column]) <= kSingularTolerance * largest) {
                    return std::nullopt;
                }
                if (pivot != column) {
                    for (size_t k = 0; k < kDimension; ++k) {
                        std::swap(a[pivot][k], a[column][k]);
                        std::swap(inverse[pivot][k], inverse[column][k]);
                    }
                }
                const double pivotInverse = 1.0 / a[column][column];
                for (size_t k = 0; k < kDimension; ++k) {
                    a[column][k] *= pivotInverse;
                    inverse[column][k] *= pivotInverse;
                }
                for (size_t row = 0; row < kDimension; ++row) {
                    if (row == column) {
                        continue;
                    }
                    const double factor = a[row][column];
                    for (size_t k = 0; k < kDimension; ++k) {
                        a[row][k] -= factor * a[column][k];
                        inverse[row][k] -= factor * inverse[column][k];
                    }
                }
            }

            Mat4d result;
            for (size_t row = 0; row < kDimension; ++row) {
                for (size_t column = 0; column < kDimension; ++column) {
                    result(row, column) = inverse[row][column];
                }
            }
            return result;
        }

        [[nodiscard]] static constexpr Mat4d Translation(const Vec3d& offset) {
            Mat4d result;
            result(0, 3) = offset.x;
            result(1, 3) = offset.y;
            result(2, 3) = offset.z;
            return result;
        }

        [[nodiscard]] static constexpr Mat4d Scale(const Vec3d& factors) {
            Mat4d result;
            result(0, 0) = factors.x;
            result(1, 1) = factors.y;
            result(2, 2) = factors.z;
            return result;
        }

        /// Counter-clockwise seen from +X looking at the origin (right-handed): +Y turns to +Z
        [[nodiscard]] static Mat4d RotationX(double radians) {
            const double c = std::cos(radians);
            const double s = std::sin(radians);
            Mat4d result;
            result(1, 1) = c;
            result(1, 2) = -s;
            result(2, 1) = s;
            result(2, 2) = c;
            return result;
        }

        /// Right-handed: +Z turns to +X, so +X turns to -Z
        [[nodiscard]] static Mat4d RotationY(double radians) {
            const double c = std::cos(radians);
            const double s = std::sin(radians);
            Mat4d result;
            result(0, 0) = c;
            result(0, 2) = s;
            result(2, 0) = -s;
            result(2, 2) = c;
            return result;
        }

        /// Right-handed: +X turns to +Y
        [[nodiscard]] static Mat4d RotationZ(double radians) {
            const double c = std::cos(radians);
            const double s = std::sin(radians);
            Mat4d result;
            result(0, 0) = c;
            result(0, 1) = -s;
            result(1, 0) = s;
            result(1, 1) = c;
            return result;
        }

        /**
         * @brief The view matrix of a camera at @p eye looking at @p target: the target lands on the -Z axis at the distance of the eye.
         *
         * @p up is the world's up (+Y for the engine), and must not be parallel to the view direction; the result is degenerate when it is
         * (or when @p eye equals @p target).
         */
        [[nodiscard]] static Mat4d LookAt(const Vec3d& eye, const Vec3d& target, const Vec3d& up) {
            const Vec3d forward = (target - eye).Normalized();
            const Vec3d side = Cross(forward, up).Normalized();
            const Vec3d cameraUp = Cross(side, forward);
            Mat4d result;
            result(0, 0) = side.x;
            result(0, 1) = side.y;
            result(0, 2) = side.z;
            result(0, 3) = -Dot(side, eye);
            result(1, 0) = cameraUp.x;
            result(1, 1) = cameraUp.y;
            result(1, 2) = cameraUp.z;
            result(1, 3) = -Dot(cameraUp, eye);
            result(2, 0) = -forward.x;
            result(2, 1) = -forward.y;
            result(2, 2) = -forward.z;
            result(2, 3) = Dot(forward, eye);
            return result;
        }

        /**
         * @brief A perspective projection from view space (looking down -Z) to clip space: depth 0 at @p nearPlane and 1 at @p farPlane
         * after the divide by w, Y up.
         *
         * @param fovYRadians the full vertical field of view, in (0, pi)
         * @param aspect width divided by height
         * @param nearPlane distance of the near plane, positive
         * @param farPlane distance of the far plane, greater than @p nearPlane
         */
        [[nodiscard]] static Mat4d Perspective(double fovYRadians, double aspect, double nearPlane, double farPlane) {
            const double focal = 1.0 / std::tan(fovYRadians * 0.5);
            const double depthRange = farPlane - nearPlane;
            Mat4d result;
            result(0, 0) = focal / aspect;
            result(1, 1) = focal;
            result(2, 2) = -farPlane / depthRange;
            result(2, 3) = -farPlane * nearPlane / depthRange;
            result(3, 2) = -1.0;
            result(3, 3) = 0.0;
            return result;
        }

        /// A box in view space (looking down -Z; @p nearPlane and @p farPlane are distances along it) to x and y in -1..1 and depth in 0..1
        [[nodiscard]] static constexpr Mat4d Orthographic(double left, double right, double bottom, double top, double nearPlane, double farPlane) {
            Mat4d result;
            result(0, 0) = 2.0 / (right - left);
            result(0, 3) = -(right + left) / (right - left);
            result(1, 1) = 2.0 / (top - bottom);
            result(1, 3) = -(top + bottom) / (top - bottom);
            result(2, 2) = -1.0 / (farPlane - nearPlane);
            result(2, 3) = -nearPlane / (farPlane - nearPlane);
            return result;
        }

        /// The attribute of each element, indexed by `row * kDimension + column`; public so `JsonWrite::WriteMath` writes the same keys
        static constexpr const char* kElementNames[kElementCount] = {"m00", "m01", "m02", "m03", "m10", "m11", "m12", "m13", "m20", "m21", "m22", "m23", "m30", "m31", "m32", "m33"};

        /// Written as 16 attributes `m<row><column>`, so a file reads the same whatever the memory order
        template <typename Serializer>
        void Serialize(Serializer& s) const {
            for (size_t row = 0; row < kDimension; ++row) {
                for (size_t column = 0; column < kDimension; ++column) {
                    s.WriteAttribute(kElementNames[row * kDimension + column], (*this)(row, column));
                }
            }
        }

        /// An attribute that is missing keeps the value its element had (the identity's, in a default-constructed matrix)
        template <typename Deserializer>
        void Deserialize(Deserializer& d) {
            for (size_t row = 0; row < kDimension; ++row) {
                for (size_t column = 0; column < kDimension; ++column) {
                    d.ReadAttribute(kElementNames[row * kDimension + column], (*this)(row, column));
                }
            }
        }

        template <typename Visitor>
        bool VisitProperties(Visitor& v) {
            bool changed = false;
            for (size_t row = 0; row < kDimension; ++row) {
                for (size_t column = 0; column < kDimension; ++column) {
                    changed |= v.Visit(kElementNames[row * kDimension + column], (*this)(row, column));
                }
            }
            return changed;
        }

    private:
        /// A pivot smaller than this fraction of the largest element makes `Inverse()` give up
        static constexpr double kSingularTolerance = 1e-9;

        constexpr void SetColumn(size_t column, const Vec4d& value) {
            (*this)(0, column) = value.x;
            (*this)(1, column) = value.y;
            (*this)(2, column) = value.z;
            (*this)(3, column) = value.w;
        }

        double _elements[kElementCount] = {1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0};
    };

}  // namespace BECore
