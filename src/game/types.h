// types.h - the handful of engine structs we touch, declared by hand.
//
// We deliberately do not include any Unreal header: the mod has to compile
// against nothing but the Windows SDK, and every layout below is checked
// against what the engine actually does on Win64.
#pragma once

#include <cmath>
#include <cstdint>

namespace sn2mm {

// UE's TVector<double>: three doubles, 24 bytes, returned in memory (not in
// registers) under the MSVC x64 ABI. Functions returning it therefore take a
// hidden out-pointer as their first argument.
struct FVector {
    double X = 0.0;
    double Y = 0.0;
    double Z = 0.0;
};

// A rotation, in degrees, matching FRotator.
struct FRotator {
    double Pitch = 0.0;
    double Yaw = 0.0;
    double Roll = 0.0;
};

inline double length2d(double x, double y) {
    return std::sqrt(x * x + y * y);
}

// Heading of a vector in the XY plane, in radians, measured like atan2(y, x).
// Unreal's yaw uses the same convention (0 = +X, positive towards +Y).
inline double headingOf(const FVector& v) {
    return std::atan2(v.Y, v.X);
}

// Wraps an angle to (-pi, pi].
inline double wrapPi(double a) {
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    while (a <= -3.14159265358979323846) {
        a += kTwoPi;
    }
    while (a > 3.14159265358979323846) {
        a -= kTwoPi;
    }
    return a;
}

}  // namespace sn2mm
