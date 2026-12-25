// Video instructions, after the pseudo code of PTX ISA 9.7.20.
#include <algorithm>

#include "interp/machine.h"

namespace gw::interp {
namespace {

using ptx::Video;
using Wide = __int128;

Wide part(uint64_t both, Video::Field f, bool is_signed) {
  const uint64_t v = both >> f.shift & ((1ull << f.width) - 1);
  return is_signed && v >> (f.width - 1) ? Wide(v) - (Wide(1) << f.width) : Wide(v);
}
Wide extended(uint32_t v, bool is_signed) { return is_signed ? Wide(int32_t(v)) : Wide(v); }

Wide clamped(Wide v, unsigned bits, bool is_signed) {
  const Wide size = Wide(1) << bits;
  return is_signed ? std::clamp<Wide>(v, -size / 2, size / 2 - 1) : std::clamp<Wide>(v, 0, size - 1);
}

bool holds(ptx::Compare c, Wide a, Wide b) {
  switch (c) {
    case ptx::Compare::Eq: return a == b;
    case ptx::Compare::Ne: return a != b;
    case ptx::Compare::Lt: return a < b;
    case ptx::Compare::Le: return a <= b;
    case ptx::Compare::Gt: return a > b;
    default: return a >= b;
  }
}

Wide primary(const Video& v, Wide a, Wide b, uint32_t c) {
  switch (v.kind) {
    case Video::Kind::Add: return a + b;
    case Video::Kind::Sub: return a - b;
    case Video::Kind::Average: return a + b >= 0 ? (a + b + 1) >> 1 : (a + b) >> 1;
    case Video::Kind::Distance: return a > b ? a - b : b - a;
    case Video::Kind::Min: return std::min(a, b);
    case Video::Kind::Max: return std::max(a, b);
    case Video::Kind::Compare: return holds(v.compare, a, b);
    case Video::Kind::ShiftLeft: return a * (Wide(1) << (v.wrap ? unsigned(b) & 31 : unsigned(std::min<Wide>(b, 32))));
    case Video::Kind::ShiftRight: return a >> (v.wrap ? unsigned(b) & 31 : unsigned(std::min<Wide>(b, 32)));
    case Video::Kind::MultiplyAdd: break;
  }
  const bool is_signed = v.signed_a || v.signed_b || v.negate_product || v.negate_c;
  Wide sum = v.negate_product ? -(a * b) : a * b;
  sum += extended(v.negate_c ? ~c : c, is_signed) + (v.negate_c || v.plus_one);
  sum >>= v.scale;
  return v.saturate ? clamped(sum, 32, is_signed) : sum;
}

void step_video(Thread& t, const Step& s) {
  const Video& v = *s.inst->video;
  const uint64_t both = uint64_t(t.get<uint32_t>(s.src[1])) << 32 | t.get<uint32_t>(s.src[0]);
  const uint32_t c = s.count > 2 ? t.get<uint32_t>(s.src[2]) : 0;
  uint32_t r = v.kind == Video::Kind::MultiplyAdd ? 0 : c;
  for (unsigned i = 0; i < v.lanes; i++) {
    const Video::Lane& lane = v.lane[i];
    Wide x = primary(v, part(both, lane.a, v.signed_a), part(both, lane.b, v.signed_b), c);
    if (v.saturate && v.kind != Video::Kind::MultiplyAdd) x = clamped(x, lane.d.width, v.signed_d);
    const int64_t kept = int64_t(uint64_t(x) << 31) >> 31;  // 33 bits
    switch (v.then) {
      case Video::Then::Add: r += uint32_t(x); break;
      case Video::Then::Min: r = uint32_t(std::min<Wide>(kept, extended(r, v.signed_d))); break;
      case Video::Then::Max: r = uint32_t(std::max<Wide>(kept, extended(r, v.signed_d))); break;
      case Video::Then::Merge:
        for (unsigned bit = 0; bit < lane.d.width; bit++) {
          const uint32_t place = 1u << (lane.d.shift + bit);
          r = uint64_t(x) >> bit & 1 ? r | place : r & ~place;
        }
    }
  }
  t.set<uint32_t>(s.dest, r);
}

}  // namespace

Handler video_handler() { return &step_video; }

}  // namespace gw::interp
