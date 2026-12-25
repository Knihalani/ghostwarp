// video.h - what a video instruction (PTX ISA 9.7.20) does, decoded from its qualifiers and the selectors of its operands.
//
// All of them have one shape. A lane reads two fields of the 64 bits b:a, extends and combines them, and clamps the result if asked to. The results are then added
// to operand c, compared with it, or put in the place of fields of c. The scalar instructions have one lane.
#pragma once
#include <cstdint>

namespace gw::ptx {

enum class Compare : uint8_t;

struct Video {
  enum class Kind : uint8_t { Add, Sub, Average, Distance, Min, Max, ShiftLeft, ShiftRight, MultiplyAdd, Compare };
  enum class Then : uint8_t { Merge, Add, Min, Max };
  struct Field {
    uint8_t shift = 0, width = 32;   // in bits
  };
  struct Lane {
    Field a, b;                      // of b:a, so the fields of b begin at 32
    Field d;                         // of the result
  };

  Kind kind = Kind::Add;
  Then then = Then::Merge;
  Compare compare{};                 // of Kind::Compare
  uint8_t lanes = 1;                 // only those that the mask of the destination selects
  Lane lane[4];
  bool signed_a = false, signed_b = false, signed_d = false;
  bool saturate = false;
  bool wrap = false;                 // shifts: the amount counts modulo 32, otherwise at most 32
  bool negate_product = false, negate_c = false, plus_one = false;  // vmad
  uint8_t scale = 0;                 // vmad: bits to shift the sum to the right
};

}  // namespace gw::ptx
