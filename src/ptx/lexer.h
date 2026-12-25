// lexer.h - PTX tokens. Private to src/ptx.
#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace gw::ptx {

// The text violates the PTX grammar. Thrown by lexer and parser, caught in Source::parse.
struct SyntaxError : std::runtime_error {
  SyntaxError(uint32_t line_, const std::string& what) : std::runtime_error(what), line(line_) {}
  uint32_t line;
};

struct Token {
  enum class Kind : uint8_t {
    End,
    Identifier,                      // add  %r1  $L__BB0_1  _ZTV1A
    Directive,                       // .entry  .f32  .shared::cta, text without the dot
    Integer,                         // value; is_unsigned if the literal is .u64 by the rules of PTX
    Float32, Float64,                // value holds the bits
    String,                          // text between the quotes, escapes untouched
    Punct,                           // one or two characters
  };
  Kind kind = Kind::End;
  bool is_unsigned = false;
  bool spaced = false;               // white space or a comment before it
  uint32_t line = 1;
  uint64_t value = 0;
  std::string_view text;

  bool is(char c) const { return kind == Kind::Punct && text.size() == 1 && text[0] == c; }
  bool is(std::string_view punct) const { return kind == Kind::Punct && text == punct; }
  bool is_directive(std::string_view name) const { return kind == Kind::Directive && text == name; }
};

class Lexer {
 public:
  explicit Lexer(std::string_view text) : at_(text.data()), end_(text.data() + text.size()) { advance(); advance(); }

  const Token& peek() const { return token_; }
  const Token& peek2() const { return next_; }
  Token take() {
    Token t = token_;
    advance();
    return t;
  }
  // Hash of all tokens read so far; independent of white space and comments.
  uint64_t hash() const { return hash_; }
  // Position right behind the last character of the current token's predecessor.
  const char* begin_of_current() const { return token_.text.data(); }

 private:
  void advance();
  Token scan();
  void skip_blanks();
  Token number(Token t);
  Token hex_float(Token t, unsigned digits);

  const char* at_;
  const char* end_;
  uint32_t line_ = 1;
  uint64_t hash_ = 0;
  bool spaced_ = false;
  Token token_, next_;
};

}  // namespace gw::ptx
