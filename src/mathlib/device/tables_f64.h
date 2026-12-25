// tables_f64.h - coefficients of the fp64 functions. Written by the scripts in fit/, see there.
#pragma once
#include "mathlib/device/ops.h"

namespace gwm {

// (e^r - 1 - r) / r^2 on |r| <= ln(2)/2
inline constexpr double kExpD[10] = {
    0x1.000000000000ap-1, 0x1.5555555555501p-3, 0x1.5555555550602p-5, 0x1.111111112574dp-7,
    0x1.6c16c184b7bdap-10, 0x1.a01a01395e1bfp-13, 0x1.a01998826058bp-16, 0x1.71defdde9a896p-19,
    0x1.28aee82a8d16cp-22, 0x1.adc721fd21f81p-26,
};

// (2^r - 1) / r on |r| <= 1/2
inline constexpr double kExp2D[12] = {
    0x1.62e42fefa39efp-1, 0x1.ebfbdff82c575p-3, 0x1.c6b08d704a1fdp-5, 0x1.3b2ab6fbaabdcp-7,
    0x1.5d87fe7869e1fp-10, 0x1.430912dd18ac3p-13, 0x1.ffcbfd8149ccfp-17, 0x1.62c0915958434p-20,
    0x1.b522b72483b54p-24, 0x1.e3363b902fab8p-28, 0x1.ed2f6fd8e66f5p-32, 0x1.f9a4408f6f323p-35,
};

// sin(r)/r = 1 - kSinFirstD r^2 + r^4 kSinTailD(r^2), |r| <= pi/2
inline constexpr double kSinFirstD = 0x1.5555555555555p-3;
inline constexpr double kSinTailD[7] = {
    0x1.11111111110c8p-7, -0x1.a01a01a014d6fp-13, 0x1.71de3a52a0b1dp-19,
    -0x1.ae6454d474503p-26, 0x1.6123cd06fc14ap-33, -0x1.ae4384400848p-41, 0x1.88329e409df98p-49,
};

// Reciprocal of the segment centre, 5 significant bits: r = m * reciprocal - 1 is exact
inline constexpr double kLogReciprocalD[16] = {
    1.0, 0x1.dp-1, 0x1.cp-1, 0x1.ap-1,
    0x1.9p-1, 0x1.8p-1, 0x1.7p-1, 0x1.6p-1,
    0x1.5p+0, 0x1.4p+0, 0x1.3p+0, 0x1.3p+0,
    0x1.2p+0, 0x1.1p+0, 0x1.1p+0, 1.0,
};

// -ln(reciprocal) = high + low; high has 38 fraction bits, so that e * ln2_high + high is exact
inline constexpr double kLnHighD[16] = {
    0.0, 0x1.9335e5d58p-4, 0x1.1178e8228p-3, 0x1.a93ed3c8ap-3,
    0x1.f991c6cb4p-3, 0x1.269621135p-2, 0x1.522ae0739p-2, 0x1.7fafa3bd8p-2,
    -0x1.1675cabacp-2, -0x1.c8ff7c79ap-3, -0x1.5ff3070a8p-3, -0x1.5ff3070a8p-3,
    -0x1.e27076e2cp-4, -0x1.f0a30c01p-5, -0x1.f0a30c01p-5, 0.0,
};

inline constexpr double kLnLowD[16] = {
    0.0, 0x1.4988ae1d5ea3fp-40, -0x1.b8421cc74be04p-43, 0x1.b3c6de57d4ef5p-40,
    -0x1.321a099af9906p-41, -0x1.236c3e20a44c5p-41, -0x1.70a0c7bf4d9c5p-40, 0x1.51bede6fdb533p-42,
    0x1.67c7f18ce0aa4p-40, -0x1.3443584bb03dep-40, 0x1.b0b0de3077d7ep-41, 0x1.b0b0de3077d7ep-41,
    0x1.0d1a161578002p-40, -0x1.62a6617cc9717p-41, -0x1.62a6617cc9717p-41, 0.0,
};

// The same for log2 and log10
inline constexpr double kLog2HighD[16] = {
    0.0, 0x1.22dadc2acp-3, 0x1.8a8980acp-3, 0x1.32bfee371p-2,
    0x1.6cb0f6866p-2, 0x1.a8ff97181p-2, 0x1.e7df5fe54p-2, 0x1.14c560fe68p-1,
    -0x1.91bba891fp-2, -0x1.49a784bcdp-2, -0x1.fbc16b902p-3, -0x1.fbc16b902p-3,
    -0x1.5c01a39fcp-3, -0x1.663f6fac8p-4, -0x1.663f6fac8p-4, 0.0,
};

inline constexpr double kLog2LowD[16] = {
    0.0, -0x1.96d25a5b8a19bp-40, -0x1.0b36665592075p-41, -0x1.1979a5db68722p-42,
    -0x1.b8afe492bf6ffp-41, 0x1.4bc302ffa76fbp-43, -0x1.d532c412ba94ep-40, 0x1.5f101c141e67p-42,
    -0x1.708b4b2b5056cp-42, -0x1.b8afe492bf6ffp-42, -0x1.a0288ea36662ap-41, -0x1.a0288ea36662ap-41,
    0x1.4bc302ffa76fbp-42, -0x1.13167ccc53826p-40, -0x1.13167ccc53826p-40, 0.0,
};

inline constexpr double kLog10HighD[16] = {
    0.0, 0x1.5e3966b8p-5, 0x1.db11ed768p-5, 0x1.715d0ce38p-4,
    0x1.b721cd17p-4, 0x1.ffbfc2bbcp-4, 0x1.25ba8215ap-3, 0x1.4d43f8276p-3,
    -0x1.e3bc1ab1p-4, -0x1.8cf183888p-4, -0x1.31b3055c4p-4, -0x1.31b3055c4p-4,
    -0x1.a30a9d608p-5, -0x1.af5f92bp-6, -0x1.af5f92bp-6, 0.0,
};

inline constexpr double kLog10LowD[16] = {
    0.0, -0x1.6d6ae44632d05p-41, -0x1.540bcd23c3e45p-41, -0x1.8504526103aaap-40,
    0x1.57e295f660b9ep-40, 0x1.e00dd60df12c3p-42, 0x1.eff840d2740f8p-40, -0x1.6df3565d4338dp-41,
    0x1.e601c2a9d5ac1p-40, 0x1.b7f364d74e068p-40, -0x1.c46006d082e6dp-42, -0x1.c46006d082e6dp-42,
    -0x1.efe9c281982d8p-41, -0x1.cc1f4dbc14db5p-43, -0x1.cc1f4dbc14db5p-43, 0.0,
};

// (ln(1 + r) - r) / r^2 on the range of r above
inline constexpr double kLog1pTailD[9] = {
    -0x1.fffffffffffe8p-2, 0x1.5555555556296p-2, -0x1.0000000035e3dp-2, 0x1.99999981b7be2p-3,
    -0x1.5555511dddd9dp-3, 0x1.24929e7ef0b4bp-3, -0x1.001038a62fa01p-3, 0x1.c6ef61188dd96p-4,
    -0x1.6fd6c6a4a9fb3p-4,
};

// log2(1 + r) = r * log2(e) - r^2 * log2(e) / 2 + r^3 * (this polynomial)
inline constexpr double kPowTailD[11] = {
    0x1.ec709dc3a03fdp-2, -0x1.71547652b82eep-2, 0x1.2776c50efa766p-2, -0x1.ec709dc3cca07p-3,
    0x1.a617629d9cc53p-3, -0x1.715474fabadb6p-3, 0x1.484b2a30da5a4p-3, -0x1.277b0376110ebp-3,
    0x1.0ca2bd979e46cp-3, -0x1.e3ac180edfd23p-4, 0x1.57b3808299b9ap-4,
};

}  // namespace gwm
