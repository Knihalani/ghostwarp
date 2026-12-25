// expression.h - symbolic values of a launch. Private to lift.
//
// When a launch is lifted, its scalars and its shape are numbers; only thread ids, loop counters, base addresses and the contents of memory stay symbolic.
//   integers    Polynomials over symbols with exact ranges. A value of width w equals its polynomial modulo 2^w; as_signed() and as_unsigned() find the
//               representative that equals the value, or fail. Nothing wraps unnoticed.
//   floats      Trees of IEEE operations, never rearranged.
//   loops       A value carried around a loop becomes a Fold (an ordered list of accumulation steps), or, if it is no accumulation, a Recurrence.
// Every node is hash-consed: equal expressions are one object, so comparing pointers compares structure.
//
// All of it lives in the Context of one lift; `ctx` is the current one of the calling thread. A question that cannot be answered throws Refusal, which
// ends the attempt with a reason.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "base/types.h"

namespace gw::lift {

using Int128 = __int128;

struct Refusal : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct Expr;
using E = const Expr*;

// ---- integers ----------------------------------------------------------------------------------------------------------------------------------

inline constexpr Int128 kInfinite = Int128(1) << 100;
struct Bounds {
  Int128 lo = -kInfinite, hi = kInfinite;  // inclusive
  bool known() const { return lo > -kInfinite && hi < kInfinite; }
};

// A product of up to four symbols, 16 bits each, sorted descending. 0 is the empty product.
using Mono = uint64_t;
inline int factor(Mono m, int i) { return int((m >> (48 - 16 * i)) & 0xffff); }  // symbol number i, 0 if there are fewer
int degree(Mono m);

// Sum of coefficient * monomial, sorted by monomial, without zero coefficients. Coefficients count modulo 2^64.
struct Poly {
  std::vector<std::pair<Mono, int64_t>> terms;
  bool operator==(const Poly& o) const { return terms == o.terms; }
  bool is_constant() const { return terms.empty() || (terms.size() == 1 && terms[0].first == 0); }
  bool is_zero() const { return terms.empty(); }
  int64_t constant_term() const { return !terms.empty() && terms[0].first == 0 ? terms[0].second : 0; }
};
Poly constant(int64_t c);
Poly symbol(int s, int64_t coefficient = 1);
Poly operator+(const Poly&, const Poly&);
Poly operator-(const Poly&, const Poly&);
Poly operator-(const Poly&);
Poly operator*(const Poly&, const Poly&);
Poly operator*(const Poly&, int64_t);
// p = c * s + (rest without s): returns c. *linear tells whether p has that form. It does not look inside atoms and quotients: see stride() in patterns.h.
int64_t linear_coef(const Poly& p, int s, bool* linear = nullptr);

enum class SymbolKind : uint8_t {
  Gid,       // global thread id along `axis`
  Counter,   // of a loop that runs T times: 0 <= s < T
  Base,      // address in the pointer slot `axis`
  Shared,    // start of the block's shared memory
  Block,     // start of the parameters (axis -1) or of module variable number `axis`: only constant fields can be read
  Atom,      // the value of the integer expression e, which is no polynomial
  Quotient,  // floor(P / d)
  Free,      // a variable with constant bounds
};
struct Symbol {
  SymbolKind k = SymbolKind::Free;
  std::string name;
  Int128 lo = -kInfinite, hi = kInfinite;  // hold unconditionally
  Poly T;
  E e = nullptr;
  Poly P;
  int64_t d = 0;
  int axis = 0;
};

// ---- expressions -------------------------------------------------------------------------------------------------------------------------------

constexpr int64_t sign_extended(int64_t v, int bits) { return int64_t(uint64_t(v) << (64 - bits)) >> (64 - bits); }
constexpr int bits_of(Ty t) { return t == Ty::I1 ? 1 : int(size_of(t)) * 8; }

enum class Kind : uint8_t {
  Int,          // p
  FloatConst,   // c
  Load,         // from address p, as memory was before the launch. aux: 0 value modulo its width, 1 zero-extended, 2 sign-extended
  Op,           // op(a...)
  IntToFloat,   // p, exact in value, rounded once
  True, False,
  AtLeastZero,  // p >= 0
  IsZero,       // p == 0
  FCmp,         // aux: LLVM predicate (bits: 1 equal, 2 greater, 4 less, 8 unordered)
  And, Or, Not,
  Select,       // a[0] ? a[1] : a[2]
  Placeholder,  // value of a loop-carried variable at the start of an iteration, while the loop is being analysed or inside its Recurrence
  Fold,         // starts from a[0] and performs the accumulation `steps` in order
  Recurrence,   // state `aux` of a system of loop-carried values, see make_recurrence
  Unknown,      // `why`
};
enum class Op : uint8_t {
  None,
  FAdd, FSub, FMul, FDiv, FNeg, Fma, Sqrt, ApproxSqrt, RSqrt, Sin, Cos, Exp, Log, FAbs, FMin, FMax, FCast, FToS, FToU, FloatBits, BitsFloat,
  IMin, IMax, UMin, UMax, IAnd, IOr, IXor, IShl, ILShr, IAShr, IDivS, IDivU, IRemS, IRemU,
};
// accumulator := accumulator <op> x [, y]
enum class StepOp : uint8_t {
  Add, Sub, Fma, Fnma, Mul,
  FMin, FMax,           // IEEE minNum and maxNum
  FMinX, FMinC,         // c = x < c ? x : c and c = c < x ? c : x: spelled with a comparison, a minimum treats NaN and signed zeros differently
  FMaxX, FMaxC,         // the same for the maximum
  IAdd, IMin, IMax, UMin, UMax, IAnd, IOr, IXor,
};
const char* step_name(StepOp);

// One step of an accumulation, or a loop around several.
struct Step {
  bool loop = false;
  StepOp op = StepOp::Add;
  E x = nullptr, y = nullptr, guard = nullptr;  // guard: the step happens only if it holds; null: always
  int counter = 0;                              // loop: for (counter = 0; counter < T; counter++) body
  Poly T;
  std::vector<Step> body;
};

struct Expr {
  Kind k;
  Ty ty;
  Op op = Op::None;
  int id = 0;                // creation order, a deterministic total order
  int aux = 0;
  Poly p;
  double c = 0;
  std::vector<E> a;
  std::vector<Step> steps;
  uint64_t hash = 0;
  const char* why = nullptr;
};

struct Context {
  std::vector<Symbol> symbols;  // number 0 is none
  std::deque<Expr> pool;
  std::unordered_multimap<uint64_t, E> table;
  std::unordered_map<E, int> atoms;
  std::vector<E> path;          // conditions known to hold where the evaluator is; range() and prove() use them
  int unique = 0;
  int64_t wraps = 0;            // coefficients that did not fit 64 bits, see Exact
  int64_t work = 0;             // nodes requested so far: the time limit of a lift
  int64_t visits = 0;           // see count_visit()
  int range_steps = 0;          // calls that the current question to range() has led to
  int printing = 0, printed = 0;  // to_string(E): depth, and nodes so far
};
extern thread_local Context* ctx;

// Makes a context current for a scope.
class Activate {
 public:
  explicit Activate(Context* c) : before_(ctx) { ctx = c; }
  ~Activate() { ctx = before_; }
  Activate(const Activate&) = delete;
  Activate& operator=(const Activate&) = delete;

 private:
  Context* before_;
};

// Polynomials that stand for exact integers (conditions, dividends, bounds), and not for a value modulo 2^w, must not wrap. Tells whether any operation since
// the construction of this object did.
class Exact {
 public:
  bool wrapped() const { return ctx->wraps != before_; }
  void check() const { if (wrapped()) throw Refusal("integer too large"); }

 private:
  int64_t before_ = ctx->wraps;
};

// Adds conditions to the path for a scope.
class Assume {
 public:
  explicit Assume(const std::vector<E>& conditions) { ctx->path.insert(ctx->path.end(), conditions.begin(), conditions.end()); }
  ~Assume() { ctx->path.resize(before_); }
  Assume(const Assume&) = delete;
  Assume& operator=(const Assume&) = delete;

 private:
  size_t before_ = ctx->path.size();
};

// Takes all conditions away for a scope: for facts that must hold everywhere, not only on this path. They come back however the scope ends. A refusal that left
// without them would let the destructor of an Assume fill the path with null pointers.
class Unconditional {
 public:
  Unconditional() { std::swap(path_, ctx->path); }
  ~Unconditional() { std::swap(path_, ctx->path); }
  Unconditional(const Unconditional&) = delete;
  Unconditional& operator=(const Unconditional&) = delete;

 private:
  std::vector<E> path_;
};

int new_symbol(SymbolKind k, const std::string& name, Int128 lo = -kInfinite, Int128 hi = kInfinite);
int new_counter(const Poly& T);
inline const Symbol& symbol_info(int s) { return ctx->symbols[size_t(s)]; }
// Expressions share their parts, so there can be exponentially more ways to a node than nodes. Everything that walks through them without creating nodes, which
// are counted by themselves, remembers where it has been or at least counts its steps here. The limit is a fraction of a second for a whole lift. In the tests,
// kernels that are replaced need less than 50 000 steps, and the longest analysis, of a checksum, takes 1.5 million.
inline void count_visit(int64_t cost = 1) {
  if ((ctx->visits += cost) > 2'000'000) throw Refusal("too complicated");
}

// Bounds of p over everything the path condition allows.
Bounds range(const Poly& p, int depth = 0);
// p >= 0, always. The only way in which a fact about integers enters a decision. False means "could not show it", never "it is false".
bool prove(const Poly& p);

// ---- constructors: they simplify, but never change the bits of a result -----------------------------------------------------------------------

E make_int(const Poly& p, Ty ty);
E make_float(double value, Ty ty);
E make_load(const Poly& address, Ty ty, int extension = 0);
E make_unknown(Ty ty, const char* why);
E make_placeholder(Ty ty);
E make_op(Op op, Ty ty, std::vector<E> a);
E make_raw_op(Op op, Ty ty, std::vector<E> a);  // without simplification
E make_int_to_float(const Poly& p, Ty ty);
E make_select(E condition, E a, E b);
E make_true();
E make_false();
E make_ge0(const Poly& p);
E make_eq0(const Poly& p);
E make_not(E e);
E make_and(E a, E b);
E make_or(E a, E b);
E make_fcmp(int predicate, E a, E b);
E make_fold(E init, std::vector<Step> steps);
// Value of state `which` after T rounds of (s_0, ..) = (step_0, ..), where the steps read the previous round through the placeholders ph_0, .. and the round
// number through symbol t. Used when no accumulation form exists. The placeholders are bound by the node.
E make_recurrence(int which, const std::vector<E>& init, const std::vector<E>& step, const std::vector<E>& ph, int t, const Poly& T);
struct RecurrenceView {
  E e;
  int states;
  explicit RecurrenceView(E r) : e(r), states(int(r->a.size()) / 3) {}
  E init(int i) const { return e->a[size_t(i)]; }
  E step(int i) const { return e->a[size_t(states + i)]; }
  E ph(int i) const { return e->a[size_t(2 * states + i)]; }
  int t() const { return e->steps[0].counter; }
  const Poly& T() const { return e->steps[0].T; }
};

// ---- questions and rewriting ------------------------------------------------------------------------------------------------------------------

inline bool is_unknown(E e) { return e->k == Kind::Unknown; }
inline int size_of(E e) { return bits_of(e->ty) / 8; }  // bytes in memory
Poly poly_of(E e);                                      // an integer expression as a polynomial; what is none becomes an atom
E sole_atom(const Poly& p);                             // the expression behind a polynomial that is just one atom, else null
Poly floor_div(const Poly& p, int64_t c);               // floor(p / c), c > 0: exact where provable, else with a Quotient symbol
bool as_signed(const Poly& p, int bits, Poly& out);     // out == the signed value of the low bits of p, always
bool as_unsigned(const Poly& p, int bits, Poly& out);
// The signed number that the low bits of p stand for, for any p: subtracts a multiple of 2^bits that is an expression of its own. bits <= 32.
Poly signed_representative(const Poly& p, int bits);
void conjuncts(E e, std::vector<E>& out);               // the operands of nested Ands
bool same_step(const Step& a, const Step& b);           // equal up to the names of loop counters
bool same_value(E a, E b);

// Simultaneous replacement of symbols and expressions, simplifying again. With den > 1, symbol den_symbol stands for its replacement divided by den; `fail`
// reports a coefficient that is not divisible.
struct Substitution {
  std::map<int, Poly> symbols;
  std::map<E, E> values;
  int den = 1, den_symbol = -1;
  bool fail = false;

  std::unordered_map<E, E> memo;
  std::unordered_map<int, Poly> symbol_memo;
};
E substitute(E e, Substitution& s);
Poly substitute(const Poly& p, Substitution& s);
Step substitute(const Step& n, Substitution& s);
E replace(E e, int s, const Poly& by);
Poly replace(const Poly& p, int s, const Poly& by);
Step replace(const Step& n, int s, const Poly& by);
std::vector<Step> replace(const std::vector<Step>& v, int s, const Poly& by);

// Does any symbol satisfy f, or any subexpression satisfy g? Looks inside atoms, quotients and folds. A visitor when both always return false.
using SymbolTest = std::function<bool(int)>;
using ExprTest = std::function<bool(E)>;
inline bool no_symbol(int) { return false; }
inline bool no_expr(E) { return false; }
bool uses(E e, const SymbolTest& f, const ExprTest& g);
bool uses(const Poly& p, const SymbolTest& f, const ExprTest& g);
bool uses(const Step& n, const SymbolTest& f, const ExprTest& g);

bool uses(E e, E what);
bool uses(const Step& n, E what);
bool uses(const Poly& p, int s);                        // also inside atoms and quotients
std::vector<E> loads_in(E e);
std::vector<E> loads_in(const Poly& p);

std::string to_string(const Poly& p);
std::string to_string(E e);
std::string to_string(const Step& n);

// ---- for the files that implement this header -------------------------------------------------------------------------------------------------

Expr node(Kind k, Ty ty);                       // a blank node
E intern(Expr e);                               // the one object equal to e
bool identical(const Step& a, const Step& b);
E recurrence_of(E e);                           // the recurrence behind a value, or null
// Is one round of the recurrence M the same as the u rounds u t, u t + 1, .. (moved by `shift`) of the recurrence with these steps, placeholders and counter t?
// State i of the latter is state at[i] of M.
bool is_unrolled(const RecurrenceView& M, const std::vector<int>& at, const std::vector<E>& step, const std::vector<E>& ph, int t, int u, const Poly& shift);

}  // namespace gw::lift
