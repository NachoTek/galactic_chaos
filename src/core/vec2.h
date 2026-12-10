// Plain 2D vector used by the headless simulation core.
// Intentionally free of Qt: the core links only the C++ standard library.
#pragma once

#include <cmath>

namespace galactic {

struct Vec2 {
    double x = 0.0;
    double y = 0.0;

    constexpr Vec2() = default;
    constexpr Vec2(double x_, double y_) : x(x_), y(y_) {}

    constexpr Vec2 operator+(const Vec2 &o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(const Vec2 &o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(double s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(double s) const { return {x / s, y / s}; }
    constexpr Vec2 &operator+=(const Vec2 &o) { x += o.x; y += o.y; return *this; }
    constexpr Vec2 &operator-=(const Vec2 &o) { x -= o.x; y -= o.y; return *this; }
    constexpr Vec2 &operator*=(double s) { x *= s; y *= s; return *this; }

    constexpr double dot(const Vec2 &o) const { return x * o.x + y * o.y; }
    constexpr double lengthSquared() const { return x * x + y * y; }
    inline double length() const { return std::sqrt(lengthSquared()); }
    inline Vec2 normalized() const {
        const double len = length();
        return len > 0.0 ? Vec2{x / len, y / len} : Vec2{};
    }
    constexpr Vec2 perpendicular() const { return {-y, x}; }
};

inline Vec2 operator*(double s, const Vec2 &v) { return v * s; }

} // namespace galactic
