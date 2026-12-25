// Operations of a warp: they run when all lanes that take part have arrived. Lanes that have returned do not take part.
#include <algorithm>

#include "executor.h"
#include "planted_bugs.h"

namespace gwref {

namespace {
template <class F>
void for_each_lane(uint32_t lanes, F f) {
  for (; lanes; lanes &= lanes - 1) f(unsigned(__builtin_ctz(lanes)));
}
}  // namespace

// Runs every warp operation whose member lanes all wait for it. Lanes whose masks are disjoint form independent groups.
bool Launch::run_warp_operations(Block& b) {
  bool any = false;
  for (size_t base = 0; base < b.threads.size(); base += kWarp) {
    Thread* warp = &b.threads[base];
    const unsigned width = unsigned(std::min<size_t>(kWarp, b.threads.size() - base));
    for (unsigned lane = 0; lane < width; ++lane) {
      const Thread& t = warp[lane];
      if (t.state != Thread::State::AtWarpOp) continue;
      uint32_t expected = 0, arrived = 0;
      for (unsigned k = 0; k < width; ++k) {
        if (warp[k].state == Thread::State::Finished || !(t.member_mask >> k & 1)) continue;
        expected |= 1u << k;
        if (warp[k].state == Thread::State::AtWarpOp && warp[k].waiting_at == t.waiting_at && warp[k].member_mask == t.member_mask) arrived |= 1u << k;
      }
      if (!(expected >> lane & 1)) fault(b, t, *t.waiting_at, "the thread is not in the member mask that it passes");
      if (arrived != expected) continue;
      warp_operation(b, *t.waiting_at, expected, warp);
      for_each_lane(expected, [&](unsigned k) {
        warp[k].state = Thread::State::Running;
        warp[k].waiting_at = nullptr;
      });
      any = true;
    }
  }
  return any;
}

void Launch::warp_operation(Block& b, const Instruction& in, uint32_t lanes, Thread* first) {
  if (in.op == Opcode::Bar) return;  // bar.warp.sync
  if (in.op == Opcode::ActiveMask) return for_each_lane(lanes, [&](unsigned k) { write(first[k], in.args[0], lanes, kU32); });

  std::vector<uint64_t> values(kWarp);
  for_each_lane(lanes, [&](unsigned k) { values[k] = read(b, first[k], in.args.at(1), in.op == Opcode::Vote ? kPred : in.type); });

  switch (in.op) {
    case Opcode::Vote: {
      uint32_t ballot = 0;
      for_each_lane(lanes, [&](unsigned k) { ballot |= uint32_t(values[k]) << k; });
      if (planted(Bug::VoteInactive) && b.threads.size() - size_t(first - b.threads.data()) >= kWarp) ballot |= ~lanes;
      return for_each_lane(lanes, [&](unsigned k) {
        if (in.has(Mod::Ballot)) return write(first[k], in.args[0], ballot, kU32);
        bool r = in.has(Mod::All) ? ballot == lanes : in.has(Mod::Any) ? ballot != 0 : ballot == 0 || ballot == lanes;  // else .uni
        write_predicate(first[k], in.args[0].reg, r);
      });
    }
    case Opcode::Match:
      return for_each_lane(lanes, [&](unsigned k) {
        uint32_t same = 0;
        for_each_lane(lanes, [&](unsigned j) { same |= uint32_t(values[j] == values[k]) << j; });
        if (!in.has(Mod::All)) return write(first[k], in.args[0], same, kU32);
        write(first[k], in.args[0], same == lanes ? lanes : 0, kU32);
        write_predicate(first[k], in.args[0].second_reg, same == lanes);
      });
    case Opcode::Redux: {
      uint64_t sum = 0;
      bool empty = true;
      for_each_lane(lanes, [&](unsigned k) {
        sum = empty ? values[k] : atomic_result(in, sum, values[k], 0) & low_mask(in.type.width());
        empty = false;
      });
      return for_each_lane(lanes, [&](unsigned k) { write(first[k], in.args[0], sum, in.type); });
    }
    case Opcode::Shfl: return shuffle(b, in, lanes, first, values);
    default: throw Error("not a warp operation: " + in.text);
  }
}

// c holds two 5-bit fields: bits 0-4 clamp value, bits 8-12 segment mask. The clamp is the highest lane of a segment that may be read, but the lowest one for
// .up. If the lane that a thread asks for is not in range it gets its own value and p = false.
void Launch::shuffle(Block& b, const Instruction& in, uint32_t lanes, Thread* first, const std::vector<uint64_t>& values) {
  for_each_lane(lanes, [&](unsigned lane) {
    Thread& t = first[lane];
    const int distance = int(read(b, t, in.args.at(2), kU32) & 31), self = int(lane);
    const uint32_t c = uint32_t(read(b, t, in.args.at(3), kU32));
    const int clamp = int(c & 31), segment = int(c >> 8 & 31);
    const int limit = (self & segment) | (clamp & ~segment);
    int source;
    bool valid;
    if (in.has(Mod::Up)) source = self - distance, valid = source >= limit;
    else if (in.has(Mod::Down)) source = self + distance, valid = source <= limit;
    else if (in.has(Mod::Bfly)) source = self ^ distance, valid = source <= limit;
    else source = (self & segment) | (distance & ~segment), valid = source <= limit;
    if (planted(Bug::ShuffleClamp) && source >= 0 && source < 32 && (lanes >> source & 1)) valid = true;
    if (!valid) source = self;
    if (!(lanes >> source & 1)) fault(b, t, in, "shuffle reads from lane " + std::to_string(source) + ", which does not take part");
    uint64_t v = values[size_t(source)];
    if (planted(Bug::ShuffleEdge) && (lane & 15) == 15) v = values[lane];
    write(t, in.args[0], v, in.type);
    write_predicate(t, in.args[0].second_reg, valid);
  });
}

}  // namespace gwref
