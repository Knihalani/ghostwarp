// Constant expressions: PTX ISA section 4.5. Integers are 64 bits wide and signed or unsigned; there is no undefined case.
#include <bit>
#include <cmath>

#include "ptx/parser.h"

namespace gw::ptx {
namespace {

int precedence(const Token& t) {
  static constexpr struct { std::string_view op; int level; } kLevels[] = {
      {"||", 1}, {"&&", 2}, {"|", 3}, {"^", 4}, {"&", 5}, {"==", 6}, {"!=", 6}, {"<", 7}, {">", 7}, {"<=", 7}, {">=", 7},
      {"<<", 8}, {">>", 8}, {"+", 9}, {"-", 9}, {"*", 10}, {"/", 10}, {"%", 10}};
  if (t.kind != Token::Kind::Punct) return 0;
  for (const auto& l : kLevels) if (l.op == t.text) return l.level;
  return 0;
}

}  // namespace

double Parser::Const::as_double() const {
  switch (kind) {
    case Kind::Signed: return double(int64_t(bits));
    case Kind::Unsigned: return double(bits);
    case Kind::Float32: return double(std::bit_cast<float>(uint32_t(bits)));
    default: return std::bit_cast<double>(bits);
  }
}

Parser::Const Parser::constant() { return ternary(); }

int64_t Parser::constant_int(const char* what) {
  const uint32_t line = peek().line;
  const Const c = constant();
  if (!c.is_integer()) fail_at(line, std::string(what) + " must be an integer");
  return int64_t(c.bits);
}

Parser::Const Parser::ternary() {
  const uint32_t line = peek().line;
  const Const condition = binary(1);
  if (!accept('?')) return condition;
  Const a = ternary();
  if (!accept(':')) fail("expected ':' of a conditional expression");
  Const b = ternary();
  if (!condition.is_integer() || a.is_integer() != b.is_integer() || a.is_float() != b.is_float()) {
    fail_at(line, "malformed conditional expression");
  }
  const bool is_unsigned = a.kind == Const::Kind::Unsigned || b.kind == Const::Kind::Unsigned;
  Const r = condition.bits ? a : b;
  if (r.is_integer() && is_unsigned) r.kind = Const::Kind::Unsigned;
  return r;
}

Parser::Const Parser::binary(int min_precedence) {
  Const a = unary();
  while (true) {
    const int level = precedence(peek());
    if (level < min_precedence || level == 0) return a;
    const Token op = lex_.take();
    const Const b = binary(level + 1);
    a = apply(op.text, a, b, op.line);
  }
}

Parser::Const Parser::unary() {
  const uint32_t line = peek().line;
  if (accept('+')) return unary();
  if (accept('-')) {
    Const c = unary();
    if (c.kind == Const::Kind::Float32) c.bits ^= 1ull << 31;
    else if (c.kind == Const::Kind::Float64) c.bits ^= 1ull << 63;
    else if (c.is_integer()) c.bits = 0 - c.bits;
    else fail_at(line, "an address cannot be negated");
    return c;
  }
  const bool logical = peek().is('!');
  if (logical || peek().is('~')) {
    lex_.take();
    Const c = unary();
    if (!c.is_integer()) fail_at(line, "operand must be an integer");
    if (logical) return {Const::Kind::Signed, c.bits == 0};
    return {Const::Kind::Unsigned, ~c.bits};
  }
  return primary();
}

Parser::Const Parser::primary() {
  const Token t = lex_.take();
  switch (t.kind) {
    case Token::Kind::Integer: {
      // mask(address): one byte of an address that is not known yet
      if (peek().is('(')) {
        lex_.take();
        Const c = constant();
        expect(')', "a mask() expression");
        const int shift = t.value ? std::countr_zero(t.value) : 1;
        if (shift % 8 || t.value >> shift != 0xff) fail_at(t.line, "the mask must select one byte");
        if (c.is_integer()) return {Const::Kind::Unsigned, (c.bits & t.value) >> shift};
        if (!c.is_address()) fail_at(t.line, "mask() needs an address or an integer");
        c.kind = Const::Kind::MaskedAddress;
        c.mask_shift = uint8_t(shift);
        return c;
      }
      return {t.is_unsigned ? Const::Kind::Unsigned : Const::Kind::Signed, t.value};
    }
    case Token::Kind::Float32: return {Const::Kind::Float32, t.value};
    case Token::Kind::Float64: return {Const::Kind::Float64, t.value};
    case Token::Kind::Punct: {
      if (!t.is('(')) break;
      if (peek().is_directive("s64") || peek().is_directive("u64")) {  // a cast
        const bool is_signed = lex_.take().text == "s64";
        expect(')', "a cast");
        Const c = unary();
        if (!c.is_integer()) fail_at(t.line, "only integers can be cast");
        c.kind = is_signed ? Const::Kind::Signed : Const::Kind::Unsigned;
        return c;
      }
      const Const c = constant();
      expect(')', "a constant expression");
      return c;
    }
    case Token::Kind::Identifier: {
      if (t.text == "generic" && accept('(')) {  // addresses are the same in and out of their state space
        const Const c = constant();
        expect(')', "generic(");
        if (!c.is_address()) fail_at(t.line, "generic() needs an address");
        return c;
      }
      Const c;
      c.kind = Const::Kind::Address;
      c.var = find_variable(t.text);
      if (!c.var) {
        c.func = find_function(t.text);
        if (!c.func) fail_at(t.line, "undefined name " + std::string(t.text));
        unit_.address_taken.push_back(c.func);
      }
      return c;
    }
    default: break;
  }
  fail_at(t.line, "expected a constant, found " + describe(t));
}

Parser::Const Parser::apply(std::string_view op, const Const& a, const Const& b, uint32_t line) const {
  using Kind = Const::Kind;
  if (a.is_address() || b.is_address()) {
    if (op == "+" && a.is_address() && b.is_integer()) { Const r = a; r.addend += int64_t(b.bits); return r; }
    if (op == "+" && b.is_address() && a.is_integer()) { Const r = b; r.addend += int64_t(a.bits); return r; }
    if (op == "-" && a.is_address() && b.is_integer()) { Const r = a; r.addend -= int64_t(b.bits); return r; }
    fail_at(line, "only integers can be added to an address");
  }
  const auto boolean = [](bool v) { return Const{Kind::Signed, v}; };

  if (a.is_float() || b.is_float()) {
    const double x = a.as_double(), y = b.as_double();
    const auto number = [](double v) { return Const{Kind::Float64, std::bit_cast<uint64_t>(v)}; };
    if (op == "+") return number(x + y);
    if (op == "-") return number(x - y);
    if (op == "*") return number(x * y);
    if (op == "/") return number(x / y);
    if (op == "<") return boolean(x < y);
    if (op == ">") return boolean(x > y);
    if (op == "<=") return boolean(x <= y);
    if (op == ">=") return boolean(x >= y);
    if (op == "==") return boolean(x == y);
    if (op == "!=") return boolean(x != y);
    fail_at(line, "operator " + std::string(op) + " needs integers");
  }
  if (!a.is_integer() || !b.is_integer()) fail_at(line, "malformed constant expression");

  const uint64_t x = a.bits, y = b.bits;
  const bool is_unsigned = a.kind == Kind::Unsigned || b.kind == Kind::Unsigned;
  const auto usual = [&](uint64_t v) { return Const{is_unsigned ? Kind::Unsigned : Kind::Signed, v}; };
  const auto less = [&](uint64_t l, uint64_t r) { return is_unsigned ? l < r : int64_t(l) < int64_t(r); };
  if (op == "+") return usual(x + y);
  if (op == "-") return usual(x - y);
  if (op == "*") return usual(x * y);
  if (op == "/") {
    if (y == 0) fail_at(line, "division by zero");
    if (is_unsigned) return usual(x / y);
    return usual(int64_t(y) == -1 ? 0 - x : uint64_t(int64_t(x) / int64_t(y)));
  }
  if (op == "%") {
    if (y == 0) fail_at(line, "division by zero");
    return {Kind::Signed, x % y};
  }
  if (op == "<<") return {a.kind, y < 64 ? x << y : 0};
  if (op == ">>") {
    if (a.kind == Kind::Unsigned) return {a.kind, y < 64 ? x >> y : 0};
    return {a.kind, uint64_t(int64_t(x) >> std::min<uint64_t>(y, 63))};
  }
  if (op == "&") return {Kind::Unsigned, x & y};
  if (op == "|") return {Kind::Unsigned, x | y};
  if (op == "^") return {Kind::Unsigned, x ^ y};
  if (op == "&&") return boolean(x && y);
  if (op == "||") return boolean(x || y);
  if (op == "==") return boolean(x == y);
  if (op == "!=") return boolean(x != y);
  if (op == "<") return boolean(less(x, y));
  if (op == ">") return boolean(less(y, x));
  if (op == "<=") return boolean(!less(y, x));
  if (op == ">=") return boolean(!less(x, y));
  fail_at(line, "unknown operator " + std::string(op));
}

}  // namespace gw::ptx
