#include "ptx/lexer.h"

#include <bit>
#include <charconv>
#include <limits>

#include "base/types.h"

namespace gw::ptx {
namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool starts_identifier(char c) { return (c | 32) >= 'a' && (c | 32) <= 'z' ? true : c == '_' || c == '$' || c == '%'; }
bool continues_identifier(char c) { return starts_identifier(c) ? c != '%' : is_digit(c); }

int digit_value(char c) {
  if (is_digit(c)) return c - '0';
  const char l = char(c | 32);
  return l >= 'a' && l <= 'f' ? l - 'a' + 10 : 99;
}

}  // namespace

void Lexer::advance() {
  token_ = next_;
  if (token_.kind != Token::Kind::End) {
    hash_ = hash_combine(hash_, hash_bytes(token_.text.data(), token_.text.size(), uint64_t(token_.kind)));
  }
  next_ = scan();
}

void Lexer::skip_blanks() {
  spaced_ = false;
  while (at_ < end_) {
    const char c = *at_;
    if (c == '\n') line_++;
    const bool two = at_ + 1 < end_;
    if (c == ' ' || (c >= '\t' && c <= '\r') || c == '\0') {
      at_++;
    } else if ((c == '/' && two && at_[1] == '/') || c == '#') {  // '#': a line marker of a preprocessor
      while (at_ < end_ && *at_ != '\n') at_++;
    } else if (c == '/' && two && at_[1] == '*') {
      const uint32_t begin = line_;
      for (at_ += 2;; at_++) {
        if (at_ + 1 >= end_) throw SyntaxError(begin, "comment is not closed");
        if (*at_ == '\n') line_++;
        if (at_[0] == '*' && at_[1] == '/') break;
      }
      at_ += 2;
    } else {
      return;
    }
    spaced_ = true;
  }
}

Token Lexer::scan() {
  skip_blanks();
  Token t;
  t.line = line_, t.spaced = spaced_;
  t.text = {at_, 0};
  if (at_ == end_) return t;
  const char* begin = at_;
  const auto finish = [&](Token::Kind kind) {
    t.kind = kind;
    t.text = {begin, size_t(at_ - begin)};
    return t;
  };
  const char c = *at_;

  if (is_digit(c)) return number(t);
  if (starts_identifier(c)) {
    at_++;
    while (at_ < end_ && continues_identifier(*at_)) at_++;
    return finish(Token::Kind::Identifier);
  }
  // A dot starts a directive or qualifier. `.2d` can only follow an opcode, `.5` only stands alone.
  if (c == '.' && at_ + 1 < end_ && (starts_identifier(at_[1]) || (is_digit(at_[1]) && !spaced_))) {
    begin = ++at_;
    while (at_ < end_ && continues_identifier(*at_)) {
      at_++;
      if (end_ - at_ > 2 && at_[0] == ':' && at_[1] == ':' && continues_identifier(at_[2])) at_ += 2;
    }
    return finish(Token::Kind::Directive);
  }
  if (c == '.') return number(t);
  if (c == '"') {
    begin = ++at_;
    while (at_ < end_ && *at_ != '"') {
      if (*at_ == '\n') throw SyntaxError(line_, "string is not closed");
      at_ += *at_ == '\\' && at_ + 1 < end_ ? 2 : 1;
    }
    if (at_ >= end_) throw SyntaxError(t.line, "string is not closed");
    finish(Token::Kind::String);
    at_++;
    return t;
  }
  static constexpr std::string_view kPairs[] = {"<<", ">>", "<=", ">=", "==", "!=", "&&", "||"};
  for (std::string_view p : kPairs) {
    if (std::string_view(at_, size_t(end_ - at_)).starts_with(p)) {
      at_ += 2;
      return finish(Token::Kind::Punct);
    }
  }
  if (std::string_view("@!,;:()[]{}<>+-*/%&|^~=?").find(c) == std::string_view::npos) {
    throw SyntaxError(line_, std::string("unexpected character '") + c + "'");
  }
  at_++;
  return finish(Token::Kind::Punct);
}

// 0f3F800000 and 0d3FF0000000000000: the bits of the value.
Token Lexer::hex_float(Token t, unsigned digits) {
  const char* begin = at_;
  at_ += 2;
  for (unsigned i = 0; i < digits; i++, at_++) {
    if (at_ == end_ || digit_value(*at_) > 15) throw SyntaxError(line_, "malformed floating-point literal");
    t.value = t.value << 4 | uint64_t(digit_value(*at_));
  }
  t.kind = digits == 8 ? Token::Kind::Float32 : Token::Kind::Float64;
  t.text = {begin, size_t(at_ - begin)};
  return t;
}

Token Lexer::number(Token t) {
  const char* begin = at_;
  const char second = at_ + 1 < end_ ? char(at_[1] | 32) : '\0';
  if (*at_ == '0' && second == 'f') return hex_float(t, 8);
  if (*at_ == '0' && second == 'd') return hex_float(t, 16);

  unsigned base = 10;
  if (*at_ == '0' && (second == 'x' || second == 'b')) {
    base = second == 'x' ? 16 : 2;
    at_ += 2;
  } else {
    // a decimal point or an exponent makes it a double
    const char* p = at_;
    while (p < end_ && is_digit(*p)) p++;
    if (p < end_ && (*p == '.' || (*p | 32) == 'e')) {
      double d = 0;
      const auto r = std::from_chars(at_, end_, d);
      if (r.ec != std::errc()) throw SyntaxError(line_, "malformed floating-point literal");
      at_ = r.ptr;
      t.kind = Token::Kind::Float64;
      t.value = std::bit_cast<uint64_t>(d);
      t.text = {begin, size_t(at_ - begin)};
      return t;
    }
    if (*at_ == '0') base = 8;
  }
  const char* digits = at_;
  for (; at_ < end_ && digit_value(*at_) < int(base); at_++) {
    if (t.value > (std::numeric_limits<uint64_t>::max() - uint64_t(digit_value(*at_))) / base) {
      throw SyntaxError(line_, "integer literal does not fit into 64 bits");
    }
    t.value = t.value * base + uint64_t(digit_value(*at_));
  }
  const bool empty = at_ == digits;
  if (at_ < end_ && *at_ == 'U') t.is_unsigned = true, at_++;
  if (empty || (at_ < end_ && continues_identifier(*at_))) throw SyntaxError(line_, "malformed integer literal");
  if (t.value >> 63) t.is_unsigned = true;
  t.kind = Token::Kind::Integer;
  t.text = {begin, size_t(at_ - begin)};
  return t;
}

}  // namespace gw::ptx
