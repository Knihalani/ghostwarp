// tables_f32.h - coefficients of the fp32 functions. Written by the scripts in fit/, see there.
#pragma once
#include "mathlib/device/ops.h"

namespace gwm {

// Odd, saturating functions as 32 polynomials of degree 5 in |x| - centre. Segment 0 starts at 0; then four segments per octave.
// Maximum relative error: tanh 2^-24.3, erf 2^-24.2.
inline constexpr float kTanhCentre[32] = {
    0.0f, 0x1.2p-3f, 0x1.6p-3f, 0x1.ap-3f, 0x1.ep-3f, 0x1.2p-2f,
    0x1.6p-2f, 0x1.ap-2f, 0x1.ep-2f, 0x1.2p-1f, 0x1.6p-1f, 0x1.ap-1f,
    0x1.ep-1f, 0x1.2p+0f, 0x1.6p+0f, 0x1.ap+0f, 0x1.ep+0f, 0x1.2p+1f,
    0x1.6p+1f, 0x1.ap+1f, 0x1.ep+1f, 0x1.2p+2f, 0x1.6p+2f, 0x1.ap+2f,
    0x1.ep+2f, 9.0f, 11.0f, 13.0f, 15.0f, 18.0f,
    22.0f, 26.0f,
};
inline constexpr float kTanhC0[32] = {
    0.0f, 0x1.1e1ddp-3f, 0x1.5c9308p-3f, 0x1.9a5f1cp-3f, 0x1.d7665cp-3f, 0x1.18a39ap-2f,
    0x1.52c2c6p-2f, 0x1.8a87e2p-2f, 0x1.bfae6ap-2f, 0x1.05087p-1f, 0x1.3157ep-1f, 0x1.5789p-1f,
    0x1.77d838p-1f, 0x1.9e5cb6p-1f, 0x1.c278a6p-1f, 0x1.d9c6fcp-1f, 0x1.e8789ep-1f, 0x1.f4bfd6p-1f,
    0x1.fbd50ap-1f, 0x1.fe767ap-1f, 0x1.ff6f18p-1f, 0x1.ffdfa6p-1f, 0x1.fffbap-1f, 0x1.ffff68p-1f,
    0x1.ffffecp-1f, 0x1.fffffep-1f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f,
};
inline constexpr float kTanhC1[32] = {
    1.0f, 0x1.f601cap-1f, 0x1.f12bp-1f, 0x1.eb715ap-1f, 0x1.e4dfbp-1f, 0x1.d98b38p-1f,
    0x1.c7f724p-1f, 0x1.b3ff3p-1f, 0x1.9e23aep-1f, 0x1.7aeae8p-1f, 0x1.49e6cp-1f, 0x1.197fcep-1f,
    0x1.d834d2p-2f, 0x1.615002p-2f, 0x1.cea746p-3f, 0x1.265e34p-3f, 0x1.6fcfa6p-4f, 0x1.64108ap-5f,
    0x1.09a7a6p-6f, 0x1.88ef68p-8f, 0x1.21a7aep-9f, 0x1.02bec8p-11f, 0x1.1832dcp-14f, 0x1.2f5ff8p-17f,
    0x1.4875bcp-20f, 0x1.05a5dap-24f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kTanhC2[32] = {
    0x1.4ece5ep-22f, -0x1.185d52p-3f, -0x1.52e8c4p-3f, -0x1.89f15cp-3f, -0x1.bdefdap-3f, -0x1.03929ep-2f,
    -0x1.2dc35cp-2f, -0x1.500dacp-2f, -0x1.6a060cp-2f, -0x1.826aecp-2f, -0x1.897e84p-2f, -0x1.79cfd4p-2f,
    -0x1.5a93f2p-2f, -0x1.1df146p-2f, -0x1.971562p-3f, -0x1.106cbap-3f, -0x1.5edbbep-4f, -0x1.5c34dcp-5f,
    -0x1.077dd6p-6f, -0x1.87e1b6p-8f, -0x1.217b8ap-9f, -0x1.01ce6ep-11f, -0x1.1b07e6p-14f, -0x1.24f688p-17f,
    -0x1.cf56b4p-20f, 0x1.7503e6p-23f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kTanhC3[32] = {
    -0x1.555b2cp-2f, -0x1.3a5804p-2f, -0x1.2f9916p-2f, -0x1.2056c4p-2f, -0x1.0eb79p-2f, -0x1.e963cep-3f,
    -0x1.98bb74p-3f, -0x1.42ea0ap-3f, -0x1.d6ae92p-4f, -0x1.bdb15p-5f, 0x1.d6aa4p-7f, 0x1.07048cp-4f,
    0x1.845398p-4f, 0x1.c68e6ep-4f, 0x1.97d3ep-4f, 0x1.33dcccp-4f, 0x1.a85eaep-5f, 0x1.bbce26p-6f,
    0x1.5994f2p-7f, 0x1.03974ap-8f, 0x1.80e966p-10f, 0x1.58970ep-12f, 0x1.7550ep-15f, 0x1.9441a4p-18f,
    0x1.b5ac18p-21f, 0x1.595db4p-25f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kTanhC4[32] = {
    0x1.ef27f2p-12f, -0x1.f9294ep-3f, 0x1.f1115cp-1f, 0x1.bb89ap-3f, -0x1.aeff78p-1f, 0x1.4c5c7ap-3f,
    0x1.ee1922p-3f, 0x1.08672p-2f, 0x1.3da416p-4f, 0x1.53e544p-3f, 0x1.eec5ep-4f, 0x1.82faeep-4f,
    0x1.e365dp-6f, 0x1.0295a6p-8f, -0x1.4c54a4p-6f, -0x1.8b84fp-6f, -0x1.627e3p-6f, -0x1.97713cp-7f,
    -0x1.5084fap-8f, -0x1.fcd7aap-10f, -0x1.78e246p-11f, -0x1.720238p-13f, -0x1.54b552p-16f, -0x1.246384p-18f,
    0x1.aa50a6p-20f, -0x1.14d902p-22f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kTanhC5[32] = {
    0x1.0a379ap-3f, -0x1.4fe014p+1f, 0x1.1350a4p+2f, 0x1.6ac11cp-1f, -0x1.1594a2p+2f, 0x1.4dba9ep-3f,
    0x1.d74ffp-3f, 0x1.d1a22cp-3f, -0x1.2c2034p-3f, -0x1.867f2ap-6f, -0x1.d4522ap-5f, -0x1.ab103ep-5f,
    -0x1.f3d984p-5f, -0x1.06812ep-5f, -0x1.2fe02ep-7f, 0x1.94014ap-10f, 0x1.287acep-8f, 0x1.04a104p-8f,
    0x1.f5edaap-10f, 0x1.93afap-11f, 0x1.328792p-12f, 0x1.1be66ep-14f, 0x1.35d95ep-17f, 0x1.4f32ccp-20f,
    0x1.6b30bep-23f, 0x1.413536p-27f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kErfCentre[32] = {
    0.0f, 0x1.2p-4f, 0x1.6p-4f, 0x1.ap-4f, 0x1.ep-4f, 0x1.2p-3f,
    0x1.6p-3f, 0x1.ap-3f, 0x1.ep-3f, 0x1.2p-2f, 0x1.6p-2f, 0x1.ap-2f,
    0x1.ep-2f, 0x1.2p-1f, 0x1.6p-1f, 0x1.ap-1f, 0x1.ep-1f, 0x1.2p+0f,
    0x1.6p+0f, 0x1.ap+0f, 0x1.ep+0f, 0x1.2p+1f, 0x1.6p+1f, 0x1.ap+1f,
    0x1.ep+1f, 0x1.2p+2f, 0x1.6p+2f, 0x1.ap+2f, 0x1.ep+2f, 9.0f,
    11.0f, 13.0f,
};
inline constexpr float kErfC0[32] = {
    0.0f, 0x1.44703ep-4f, 0x1.8c36bep-4f, 0x1.d3cbf8p-4f, 0x1.0d939p-3f, 0x1.42d7fcp-3f,
    0x1.89501p-3f, 0x1.cf076ep-3f, 0x1.09eed6p-2f, 0x1.3c9aa8p-2f, 0x1.7e1594p-2f, 0x1.bccfecp-2f,
    0x1.f86faap-2f, 0x1.25b8a8p-1f, 0x1.569244p-1f, 0x1.7fb9cp-1f, 0x1.a1551ap-1f, 0x1.c6dad2p-1f,
    0x1.e5768cp-1f, 0x1.f4f694p-1f, 0x1.fbe61ep-1f, 0x1.ff4046p-1f, 0x1.fff2dp-1f, 0x1.ffff7p-1f,
    0x1.fffffcp-1f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f,
};
inline constexpr float kErfC1[32] = {
    0x1.20dd76p+0f, 0x1.1f70c4p+0f, 0x1.1ebd54p+0f, 0x1.1de698p+0f, 0x1.1cecdcp+0f, 0x1.1b3572p+0f,
    0x1.1874dep+0f, 0x1.153068p+0f, 0x1.116cd8p+0f, 0x1.0ae55p+0f, 0x1.00abdp+0f, 0x1.e9d5a8p-1f,
    0x1.cfc41ep-1f, 0x1.a5074ep-1f, 0x1.681ff2p-1f, 0x1.2a8ddp-1f, 0x1.dfca26p-2f, 0x1.45e99cp-2f,
    0x1.5ce596p-3f, 0x1.499d48p-4f, 0x1.12ceb2p-5f, 0x1.d41438p-8f, 0x1.33630ep-11f, 0x1.e9b5d6p-16f,
    0x1.d936f2p-21f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kErfC2[32] = {
    0.0f, -0x1.424edep-4f, -0x1.88d2d4p-4f, -0x1.d0c8a6p-4f, -0x1.0b11dp-3f, -0x1.3e844ep-3f,
    -0x1.8121c6p-3f, -0x1.c2e59cp-3f, -0x1.0009f4p-2f, -0x1.2c2aecp-2f, -0x1.60e284p-2f, -0x1.8df906p-2f,
    -0x1.b2b556p-2f, -0x1.d99f6cp-2f, -0x1.ef2ebp-2f, -0x1.e52b78p-2f, -0x1.c1cc18p-2f, -0x1.6ea54cp-2f,
    -0x1.dfbb7ap-3f, -0x1.0bd2eap-3f, -0x1.01936p-4f, -0x1.07237p-6f, -0x1.a61814p-10f, -0x1.917feap-14f,
    -0x1.584954p-19f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kErfC3[32] = {
    -0x1.812746p-2f, -0x1.79fce8p-2f, -0x1.721554p-2f, -0x1.75f66p-2f, -0x1.73059ap-2f, -0x1.6b0764p-2f,
    -0x1.5f1c6p-2f, -0x1.538672p-2f, -0x1.4301eep-2f, -0x1.2b708ep-2f, -0x1.056d98p-2f, -0x1.b5514ep-3f,
    -0x1.5a691p-3f, -0x1.9c1f98p-4f, -0x1.a42af4p-7f, 0x1.fdbd52p-5f, 0x1.e4d70ap-4f, 0x1.4cb3dp-3f,
    0x1.437514p-3f, 0x1.d66322p-4f, 0x1.143ea2p-4f, 0x1.63f30ep-6f, 0x1.697db2p-9f, 0x1.99cfcp-13f,
    0x1.0a5856p-17f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kErfC4[32] = {
    0.0f, -0x1.0d8eep+2f, -0x1.6e86dap+2f, 0x1.ac5ba8p-1f, -0x1.490832p-2f, -0x1.c104e6p-4f,
    -0x1.cc8292p-1f, 0x1.095078p+0f, -0x1.1181ccp+0f, 0x1.8f7cdap-5f, 0x1.ee635p-4f, 0x1.3d7c54p-3f,
    0x1.bd97ccp-4f, 0x1.63ca4p-3f, 0x1.5862e6p-3f, 0x1.198a14p-3f, 0x1.6ec112p-4f, 0x1.c83a4ap-6f,
    -0x1.ee78ecp-6f, -0x1.925502p-5f, -0x1.60de12p-5f, -0x1.3e0e14p-6f, -0x1.bcc388p-9f, -0x1.2fa70ep-12f,
    -0x1.c3de32p-16f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};
inline constexpr float kErfC5[32] = {
    0x1.ce2f22p-4f, -0x1.1dfb34p+5f, -0x1.72027cp+6f, 0x1.2a655ap+3f, 0x1.f59afap+3f, 0x1.34b0b6p-1f,
    -0x1.e1064ap+1f, 0x1.5f0ddap+1f, -0x1.642e38p+2f, -0x1.c786f2p-4f, 0x1.29a6cap-4f, -0x1.955652p-5f,
    -0x1.8ab4ecp-4f, -0x1.4f9e9ep-6f, -0x1.4be6aep-5f, -0x1.bd57p-5f, -0x1.26dd48p-4f, -0x1.f56b34p-5f,
    -0x1.f67958p-6f, -0x1.252d1ep-9f, 0x1.7249eap-7f, 0x1.5b6af6p-7f, 0x1.730002p-9f, 0x1.5af08cp-12f,
    0x1.4e40f8p-16f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f,
};

// powf. m = 2^e-free mantissa in [0.75, 1.5), segment i from its top 5 fraction bits: kPowReciprocal[i] is close to 1/m and so short that
// r = m * reciprocal - 1 is exact; -log2(reciprocal) = kPowLogHigh[i] + kPowLogLow[i].
inline constexpr float kPowReciprocal[32] = {
    1.0f, 0x1.e8p-1f, 0x1.d8p-1f, 0x1.dp-1f, 0x1.cp-1f, 0x1.b8p-1f,
    0x1.a8p-1f, 0x1.ap-1f, 0x1.98p-1f, 0x1.88p-1f, 0x1.8p-1f, 0x1.78p-1f,
    0x1.7p-1f, 0x1.68p-1f, 0x1.6p-1f, 0x1.58p-1f, 0x1.5p+0f, 0x1.48p+0f,
    0x1.48p+0f, 0x1.4p+0f, 0x1.38p+0f, 0x1.3p+0f, 0x1.3p+0f, 0x1.28p+0f,
    0x1.2p+0f, 0x1.2p+0f, 0x1.18p+0f, 0x1.1p+0f, 0x1.1p+0f, 0x1.08p+0f,
    0x1.08p+0f, 1.0f,
};
inline constexpr float kPowLogHigh[32] = {
    0.0f, 0x1.1bcp-4f, 0x1.e0cp-4f, 0x1.22ep-3f, 0x1.8a8p-3f, 0x1.bfcp-3f,
    0x1.16ap-2f, 0x1.32cp-2f, 0x1.4f7p-2f, 0x1.8a9p-2f, 0x1.a9p-2f, 0x1.c82p-2f,
    0x1.e7ep-2f, 0x1.0428p-1f, 0x1.14c8p-1f, 0x1.25cp-1f, -0x1.91cp-2f, -0x1.6e2p-2f,
    -0x1.6e2p-2f, -0x1.49ap-2f, -0x1.244p-2f, -0x1.fbcp-3f, -0x1.fbcp-3f, -0x1.adp-3f,
    -0x1.5cp-3f, -0x1.5cp-3f, -0x1.08cp-3f, -0x1.664p-4f, -0x1.664p-4f, -0x1.6b8p-5f,
    -0x1.6b8p-5f, 0.0f,
};
inline constexpr float kPowLogLow[32] = {
    0.0f, -0x1.9ab4p-17f, -0x1.ca2e1ap-17f, -0x1.48f554p-17f, 0x1.30158p-16f, 0x1.9eap-17f,
    -0x1.fd64ep-17f, -0x1.1c8f12p-22f, -0x1.134c4ep-20f, -0x1.9fd502p-16f, -0x1.a39fbep-20f, -0x1.88f4aep-16f,
    -0x1.40358ep-19f, 0x1.ea5cd4p-16f, -0x1.4f80ccp-16f, 0x1.408c78p-18f, 0x1.15db84p-16f, -0x1.0e6ce8p-17f,
    -0x1.0e6ce8p-17f, -0x1.e12f34p-16f, -0x1.eac382p-20f, -0x1.6b9026p-19f, -0x1.6b9026p-19f, 0x1.43a496p-16f,
    -0x1.a39fbep-19f, -0x1.a39fbep-19f, -0x1.62336ap-17f, 0x1.20a6dep-21f, 0x1.20a6dep-21f, -0x1.69bac8p-16f,
    -0x1.69bac8p-16f, 0.0f,
};

// log2f: the segment of the mantissa m in [0.75, 1.5) is given by its top four fraction bits. c = kLog2Reciprocal is close to 1 / m, and
// -log2(c) = kLog2High + kLog2Low, where the high part has 15 fraction bits. Written by fit/log2_tables.py.
inline constexpr float kLog2Reciprocal[16] = {
    0x1p+0f, 0x1.dp-1f, 0x1.cp-1f, 0x1.ap-1f,
    0x1.9p-1f, 0x1.8p-1f, 0x1.7p-1f, 0x1.6p-1f,
    0x1.5p+0f, 0x1.4p+0f, 0x1.3p+0f, 0x1.3p+0f,
    0x1.2p+0f, 0x1.1p+0f, 0x1.1p+0f, 0x1p+0f,
};
inline constexpr float kLog2High[16] = {
    0x0p+0f, 0x1.22ep-3f, 0x1.8a9p-3f, 0x1.32cp-2f,
    0x1.6cbp-2f, 0x1.a9p-2f, 0x1.e7ep-2f, 0x1.14c4p-1f,
    -0x1.91b8p-2f, -0x1.49a8p-2f, -0x1.fbcp-3f, -0x1.fbcp-3f,
    -0x1.5cp-3f, -0x1.664p-4f, -0x1.664p-4f, 0x0p+0f,
};
inline constexpr float kLog2Low[16] = {
    0x0p+0f, -0x1.48f554p-17f, -0x1.9fd502p-17f, -0x1.1c8f12p-22f,
    0x1.ed0cbap-19f, -0x1.a39fbep-20f, -0x1.40358ep-19f, 0x1.60fe68p-17f,
    -0x1.d448f8p-17f, 0x1.ed0cbap-20f, -0x1.6b9026p-19f, -0x1.6b9026p-19f,
    -0x1.a39fbep-19f, 0x1.20a6dep-21f, 0x1.20a6dep-21f, 0x0p+0f,
};

}  // namespace gwm
