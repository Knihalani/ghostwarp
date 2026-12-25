// See sort_step.h.
//
// The proof for one launch works on the binary digits of the thread id. For a step at distance h whose direction depends on bit c, the id is written as
//     id = low + h * digit_h + 2h * middle + 2^c * digit_c + 2^(c+1) * high
// with symbols for low, middle and high, and the two digits are tried as 0 and 1. In each of these cases all shifts, masks and xors of the kernel become polynomials
// without rounding, conditions on the id become constants, and what the kernel does to the two keys can be read off for all threads of the case at once.
#include "lift/sort_step.h"

#include <algorithm>

#include "lift/patterns.h"

namespace gw::lift {
namespace {

bool is_power_of_two(int64_t x) { return x > 0 && (x & (x - 1)) == 0; }
int log2_of(int64_t x) { return __builtin_ctzll(uint64_t(x)); }

// What a launch does to the keys, for one case of digits.
struct Case {
  std::vector<Effect> effects;         // after substitution of the digits
  Poly lower, upper;                   // byte offsets of the two keys
  bool idle = true;                    // no thread stores anything
  bool down = false;
};

class Reader {
 public:
  explicit Reader(const Summary& s) : s_(s) {}
  std::optional<SortStep> read();

 private:
  std::optional<SortStep> with_selector(int selector);
  bool read_case(const Poly& id, const Poly& expected_position, Case& c);
  bool is_key(E e) const;
  bool compared(E e);
  bool condition(E e);
  bool one_of_the_keys(E e);
  bool stored_key(const Case& c, bool lower_is_smaller, int* at_lower, int* at_upper);

  const Summary& s_;
  SortStep step_;
  int64_t bytes_ = 4, half_ = 1, n_ = 0;
  bool one_thread_per_pair_ = false;
  E keys_[2] = {};                     // loads of the current case: the lower and the upper key
  bool saw_signed_ = false, saw_unsigned_ = false, saw_float_ = false;  // how keys are compared
};

// ---- expressions that look at two keys --------------------------------------------------------------------------------------------------------

bool Reader::is_key(E e) const {
  e = sole(e);
  return e->k == Kind::Load && std::any_of(std::begin(keys_), std::end(keys_), [e](E key) { return key && e->p == key->p && size_of(e) == size_of(key); });
}
// One side of a comparison of two keys. Notes how it is compared.
bool Reader::compared(E e) {
  if (!is_key(e)) return false;
  e = sole(e);
  (is_float(e->ty) ? saw_float_ : e->aux == 1 ? saw_unsigned_ : saw_signed_) = true;
  return true;
}
// A condition that depends on nothing but which key is smaller. Then its value for one pair in each order tells its value for all pairs of different keys.
bool Reader::condition(E e) {
  if (loads_in(e).empty()) return true;
  switch (e->k) {
    case Kind::And: case Kind::Or: case Kind::Not: return std::all_of(e->a.begin(), e->a.end(), [this](E x) { return condition(x); });
    case Kind::FCmp: return compared(e->a[0]) && compared(e->a[1]);
    case Kind::AtLeastZero: case Kind::IsZero: {  // x - y >= 0, x - y - 1 >= 0, x - y == 0
      int64_t sum = 0;
      int keys = 0;
      for (const auto& [factors, c] : e->p.terms) {
        if (!factors) {
          if (c != -1 || e->k == Kind::IsZero) return false;
          continue;
        }
        const Symbol S = symbol_info(factor(factors, 0));
        if (degree(factors) != 1 || S.k != SymbolKind::Atom || (c != 1 && c != -1)) return false;
        if (e->k == Kind::IsZero ? !is_key(S.e) : !compared(S.e)) return false;  // equality is the same for signed and unsigned numbers
        sum += c, keys++;
      }
      return keys == 2 && sum == 0;
    }
    default: return false;
  }
}
// A value that is one of the two keys, whatever they are; which one depends on their order only. So where both are equal, it is that value.
bool Reader::one_of_the_keys(E e) {
  e = sole(e);
  if (e->k == Kind::Select) return condition(e->a[0]) && one_of_the_keys(e->a[1]) && one_of_the_keys(e->a[2]);
  if (e->k != Kind::Op) return is_key(e);
  switch (e->op) {
    case Op::FMin: case Op::FMax: case Op::IMin: case Op::IMax: return compared(e->a[0]) && compared(e->a[1]);
    case Op::UMin: case Op::UMax: saw_unsigned_ = true; return is_key(e->a[0]) && is_key(e->a[1]);
    default: return false;
  }
}

// Which key is at the lower and at the upper position after the launch: 0 the one that was at the lower position, 1 the other one. For keys in the given order.
bool Reader::stored_key(const Case& c, bool lower_is_smaller, int* at_lower, int* at_upper) {
  *at_lower = 0, *at_upper = 1;
  Substitution values;
  const bool wide = bytes_ == 8;
  for (int side = 0; side < 2; side++) {
    const int number = side == int(lower_is_smaller);
    const Ty as_int = wide ? Ty::I64 : Ty::I32, as_float = wide ? Ty::F64 : Ty::F32;
    values.values[make_load(keys_[side]->p, as_float, 0)] = make_float(number, as_float);
    for (int extension = 0; extension < 3; extension++) values.values[make_load(keys_[side]->p, as_int, extension)] = make_int(constant(number), as_int);
  }
  for (const Effect& e : c.effects) {
    const E happens = substitute(e.pred, values), stored = substitute(e.val, values);
    if (happens->k == Kind::False) continue;
    if (happens->k != Kind::True) return false;
    double v;
    if (stored->k == Kind::FloatConst) v = stored->c;
    else if (stored->k == Kind::Int && stored->p.is_constant()) v = double(stored->p.constant_term());
    else return false;
    const int which = (v == 1) == lower_is_smaller;
    if (e.addr == c.lower) *at_lower = which;
    else if (e.addr == c.upper) *at_upper = which;
    else return false;
  }
  return true;
}

// ---- one case ---------------------------------------------------------------------------------------------------------------------------------------

// The threads `id` compare the keys at expected_position and at its partner, or do nothing. False if neither can be shown.
bool Reader::read_case(const Poly& id, const Poly& expected_position, Case& c) {
  Substitution digits;
  digits.symbols[s_.gid[0]] = id;
  c.idle = true;
  for (Effect e : s_.effects) {
    e.pred = substitute(e.pred, digits);
    if (e.pred->k == Kind::False) continue;
    c.idle = false;
    e.addr = substitute(e.addr, digits);
    e.val = substitute(e.val, digits);
    c.effects.push_back(e);
  }
  if (c.idle) return true;

  const Poly base = constant(step_.at);
  c.lower = base + expected_position * bytes_;
  if (step_.mirrored) {                // block + (2h - 1 - offset), where position = block + offset: the offset is what a block of 2h leaves
    const Poly offset = expected_position - floor_div(expected_position, 2 * half_) * (2 * half_);
    c.upper = c.lower + (constant(2 * half_ - 1) - offset - offset) * bytes_;
  } else {
    c.upper = c.lower + constant(half_ * bytes_);
  }
  // Every load must be one of the two keys, spelled as an address relative to the same buffer.
  keys_[0] = keys_[1] = nullptr;
  std::vector<E> loads;
  for (const Effect& e : c.effects)
    for (E x : {e.val, e.pred})
      for (E l : loads_in(x)) loads.push_back(l);
  for (E l : loads) {
    const LoadRef r = load_ref(l);
    if (r.base != s_.effects[0].base || size_of(l) != bytes_) return false;
    if (r.addr == c.lower) keys_[0] = l;
    else if (r.addr == c.upper) keys_[1] = l;
    else return false;
  }
  if (!keys_[0] || !keys_[1]) return false;
  for (const Effect& e : c.effects)
    if (!one_of_the_keys(e.val) || !condition(e.pred)) return false;

  int lower_up, upper_up, lower_down, upper_down;  // the pair was in order, or in reverse
  if (!stored_key(c, true, &lower_up, &upper_up) || !stored_key(c, false, &lower_down, &upper_down)) return false;
  const bool sorts_up = lower_up == 0 && upper_up == 1 && lower_down == 1 && upper_down == 0;
  const bool sorts_down = lower_up == 1 && upper_up == 0 && lower_down == 0 && upper_down == 1;
  c.down = sorts_down;
  return sorts_up || sorts_down;
}

// ---- the launch -------------------------------------------------------------------------------------------------------------------------------------

// All threads together do the step, with a direction that depends on bit `selector` of the position.
std::optional<SortStep> Reader::with_selector(int selector) {
  const int64_t h = half_, c = int64_t(1) << selector;
  const bool uniform = c == n_;
  const auto digits_below = [](const char* name, int64_t count) { return count > 1 ? symbol(new_symbol(SymbolKind::Free, name, 0, count - 1)) : Poly(); };
  const Poly low = digits_below("low", h), middle = digits_below("middle", c / (2 * h)), high = uniform ? Poly() : digits_below("high", n_ / (2 * c));
  step_.selector = selector;
  for (int digit_c = 0; digit_c < (uniform ? 1 : 2); digit_c++) {
    const Poly position = low + middle * (2 * h) + constant(digit_c * c) + high * (2 * c);  // of the lower key: digit h is 0
    Case active;
    const Poly id = one_thread_per_pair_ ? low + middle * h + constant(digit_c * c / 2) + high * c : position;
    if (!read_case(id, position, active) || active.idle) return {};
    step_.down[digit_c] = active.down;
    if (one_thread_per_pair_) continue;
    Case other;                        // the threads of the upper keys have nothing to do
    if (!read_case(position + constant(h), position, other) || !other.idle) return {};
  }
  if (uniform) step_.down[1] = step_.down[0];
  if (saw_float_ + saw_signed_ + saw_unsigned_ != 1) return {};
  using Key = SortStep::Key;
  step_.key = bytes_ == 4 ? saw_float_ ? Key::F32 : saw_signed_ ? Key::I32 : Key::U32 : saw_float_ ? Key::F64 : saw_signed_ ? Key::I64 : Key::U64;
  return step_;
}

std::optional<SortStep> Reader::read() {
  if (!s_.ok || s_.effects.empty() || s_.effects.size() > 8 || s_.extent[1] != 1 || s_.extent[2] != 1) return {};
  const Effect& first = s_.effects[0];
  const Symbol buffer = symbol_info(first.base);
  if (buffer.k != SymbolKind::Base) return {};
  for (const Effect& e : s_.effects)
    if (e.kind != Effect::Set || e.base != first.base || bits_of(e.ty) != bits_of(first.ty) || !e.loops.empty() || e.phase != 0) return {};
  bytes_ = bits_of(first.ty) / 8;
  if (bytes_ != 4 && bytes_ != 8) return {};
  step_.slot = buffer.axis;

  // The pair of thread 0 tells the distance: that thread has the first key in every network.
  Substitution zero;
  zero.symbols[s_.gid[0]] = Poly();
  int64_t least = INT64_MAX, most = INT64_MIN;
  for (const Effect& e : s_.effects) {
    const Poly at = substitute(e.addr, zero);
    if (!at.is_constant()) return {};
    least = std::min(least, at.constant_term()), most = std::max(most, at.constant_term());
  }
  const int64_t gap = (most - least) / bytes_;
  if (gap < 1 || (most - least) % bytes_ != 0 || least % bytes_ != 0 || !(is_power_of_two(gap) || is_power_of_two(gap + 1))) return {};
  step_.at = least;
  step_.mirrored = !is_power_of_two(gap);
  half_ = step_.mirrored ? (gap + 1) / 2 : gap;
  step_.distance = log2_of(half_);

  // One thread per key, of which half are idle, or one thread per pair. More threads than that must be idle.
  const int64_t threads = s_.extent[0], used = int64_t(1) << (63 - __builtin_clzll(uint64_t(threads)));
  for (const bool per_pair : {false, true}) {
    one_thread_per_pair_ = per_pair;
    n_ = per_pair ? 2 * used : used;
    if (n_ < 2 * half_) continue;
    step_.log_n = log2_of(n_);
    if (used < threads) {
      const Poly beyond = constant(used) + symbol(new_symbol(SymbolKind::Free, "beyond", 0, threads - used - 1));
      Case c;
      if (!read_case(beyond, beyond, c) || !c.idle) continue;
    }
    for (int selector = step_.log_n; selector > step_.distance; selector--) {
      saw_signed_ = saw_unsigned_ = saw_float_ = false;
      if (const auto r = with_selector(selector)) return r;
    }
  }
  return {};
}

}  // namespace

std::optional<SortStep> sort_step(const Summary& s) {
  const Activate activate(s.ctx.get());
  try {
    return Reader(s).read();
  } catch (const Refusal&) {
    return {};
  }
}

bool SortSequence::add(const SortStep& s) {
  if (!started_) {                     // single keys are sorted in both directions
    started_ = true;
    key_ = s.key, log_n_ = s.log_n, size_ = 0, next_ = -1;
  }
  if (s.key != key_ || s.log_n != log_n_) return false;
  if (next_ < 0) {                     // the first step of the merge of two sorted halves
    if (size_ == log_n_ || s.distance != size_) return false;
    if (size_ > 0 && (down_[0] == down_[1]) != s.mirrored) return false;
    size_++;
    next_ = s.distance;
    if (s.down[0] != s.down[1] && s.selector != size_) return false;  // one direction per block
    down_[0] = s.down[0], down_[1] = s.down[1];
  } else {
    if (s.distance != next_ || s.mirrored) return false;
    if (s.down[0] != s.down[1] ? s.selector != size_ : down_[0] != down_[1] && size_ < log_n_) return false;
    if (s.down[0] != down_[0] || (size_ < log_n_ && s.down[1] != down_[1])) return false;
  }
  next_--;
  return true;
}

}  // namespace gw::lift
