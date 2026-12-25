// A recursive-descent parser for the PTX that clang and nvcc print. It is strict: an unknown directive, opcode or modifier is an error that names the
// line, because an oracle that guesses is worthless.
#include <algorithm>
#include <map>
#include <optional>
#include <utility>

#include "numbers.h"
#include "ptx.h"

namespace gwref {

namespace {

struct Token {
  std::string text;
  int line;
};

bool is_word_char(char c) { return isalnum((unsigned char)c) || c == '_' || c == '$' || c == '%' || c == '.'; }

std::vector<Token> tokenize(const std::string& src) {
  std::vector<Token> out;
  int line = 1;
  size_t i = 0, n = src.size();
  while (i < n) {
    char c = src[i];
    if (c == '\n') {
      ++line, ++i;
    } else if (isspace((unsigned char)c) || c == '\0') {
      ++i;
    } else if (c == '/' && i + 1 < n && src[i + 1] == '/') {
      while (i < n && src[i] != '\n') ++i;
    } else if (c == '/' && i + 1 < n && src[i + 1] == '*') {
      size_t end = src.find("*/", i + 2);
      if (end == std::string::npos) throw Error("PTX parse error line " + std::to_string(line) + ": unterminated comment");
      line += int(std::count(src.begin() + long(i), src.begin() + long(end), '\n'));
      i = end + 2;
    } else if (c == '"') {
      size_t end = src.find('"', i + 1);
      if (end == std::string::npos) throw Error("PTX parse error line " + std::to_string(line) + ": unterminated string");
      out.push_back({src.substr(i, end - i + 1), line});
      i = end + 1;
    } else if (is_word_char(c)) {
      size_t j = i;
      while (j < n && is_word_char(src[j])) ++j;
      out.push_back({src.substr(i, j - i), line});
      i = j;
    } else {
      out.push_back({std::string(1, c), line});
      ++i;
    }
  }
  return out;
}

const std::map<std::string_view, Opcode>& opcodes() {
  static const std::map<std::string_view, Opcode> table = {
      {"abs", Opcode::Abs}, {"activemask", Opcode::ActiveMask}, {"add", Opcode::Add}, {"addc", Opcode::Addc}, {"and", Opcode::And},
      {"atom", Opcode::Atom}, {"bar", Opcode::Bar}, {"barrier", Opcode::Bar}, {"bfe", Opcode::Bfe}, {"bfi", Opcode::Bfi}, {"bfind", Opcode::Bfind},
      {"bmsk", Opcode::Bmsk}, {"bra", Opcode::Bra}, {"brev", Opcode::Brev}, {"brx", Opcode::Brx}, {"call", Opcode::Call}, {"clz", Opcode::Clz},
      {"cnot", Opcode::Cnot}, {"copysign", Opcode::Copysign}, {"cos", Opcode::Cos}, {"cvt", Opcode::Cvt}, {"cvta", Opcode::Cvta}, {"div", Opcode::Div},
      {"dp2a", Opcode::Dp2a}, {"dp4a", Opcode::Dp4a}, {"ex2", Opcode::Ex2}, {"exit", Opcode::Exit}, {"fence", Opcode::Fence}, {"membar", Opcode::Fence},
      {"fma", Opcode::Fma}, {"fns", Opcode::Fns}, {"isspacep", Opcode::Isspacep}, {"ld", Opcode::Ld}, {"ldu", Opcode::Ld}, {"lg2", Opcode::Lg2},
      {"lop3", Opcode::Lop3}, {"mad", Opcode::Mad}, {"mad24", Opcode::Mad24}, {"madc", Opcode::Madc}, {"match", Opcode::Match}, {"max", Opcode::Max},
      {"min", Opcode::Min}, {"mov", Opcode::Mov}, {"mul", Opcode::Mul}, {"mul24", Opcode::Mul24}, {"neg", Opcode::Neg}, {"nop", Opcode::Nop},
      {"prefetch", Opcode::Nop}, {"pmevent", Opcode::Nop}, {"not", Opcode::Not}, {"or", Opcode::Or}, {"popc", Opcode::Popc}, {"prmt", Opcode::Prmt},
      {"rcp", Opcode::Rcp}, {"red", Opcode::Red}, {"redux", Opcode::Redux}, {"rem", Opcode::Rem}, {"ret", Opcode::Ret}, {"rsqrt", Opcode::Rsqrt},
      {"sad", Opcode::Sad}, {"selp", Opcode::Selp}, {"set", Opcode::Set}, {"setp", Opcode::Setp}, {"shf", Opcode::Shf}, {"shfl", Opcode::Shfl},
      {"shl", Opcode::Shl}, {"shr", Opcode::Shr}, {"sin", Opcode::Sin}, {"slct", Opcode::Slct}, {"sqrt", Opcode::Sqrt}, {"st", Opcode::St},
      {"sub", Opcode::Sub}, {"subc", Opcode::Subc}, {"szext", Opcode::Szext}, {"tanh", Opcode::Tanh}, {"testp", Opcode::Testp}, {"trap", Opcode::Trap},
      {"vote", Opcode::Vote}, {"xor", Opcode::Xor}};
  return table;
}

const std::map<std::string_view, Mod>& modifiers() {
  static const std::map<std::string_view, Mod> table = {
      {"ftz", Mod::Ftz}, {"sat", Mod::Sat}, {"approx", Mod::Approx}, {"full", Mod::Full}, {"wide", Mod::Wide}, {"hi", Mod::Hi}, {"lo", Mod::Lo},
      {"cc", Mod::Cc}, {"clamp", Mod::Clamp}, {"wrap", Mod::Wrap}, {"sync", Mod::Sync}, {"uni", Mod::Uni}, {"abs", Mod::Abs}, {"xorsign", Mod::XorSign},
      {"NaN", Mod::NaN}, {"shiftamt", Mod::ShiftAmt}, {"to", Mod::To}, {"idx", Mod::Idx}, {"eq", Mod::Eq}, {"ne", Mod::Ne}, {"lt", Mod::Lt},
      {"le", Mod::Le}, {"gt", Mod::Gt}, {"ge", Mod::Ge}, {"ls", Mod::Ls}, {"hs", Mod::Hs}, {"equ", Mod::Equ}, {"neu", Mod::Neu}, {"ltu", Mod::Ltu},
      {"leu", Mod::Leu}, {"gtu", Mod::Gtu}, {"geu", Mod::Geu}, {"num", Mod::Num}, {"nan", Mod::IsNan}, {"and", Mod::And}, {"or", Mod::Or},
      {"xor", Mod::Xor}, {"add", Mod::Add}, {"min", Mod::Min}, {"max", Mod::Max}, {"inc", Mod::Inc}, {"dec", Mod::Dec}, {"exch", Mod::Exch},
      {"cas", Mod::Cas}, {"all", Mod::All}, {"any", Mod::Any}, {"ballot", Mod::Ballot}, {"up", Mod::Up}, {"down", Mod::Down}, {"bfly", Mod::Bfly},
      {"popc", Mod::Popc}, {"warp", Mod::Warp}, {"red", Mod::Red}, {"f4e", Mod::F4e}, {"b4e", Mod::B4e}, {"rc8", Mod::Rc8}, {"ecl", Mod::Ecl},
      {"ecr", Mod::Ecr}, {"rc16", Mod::Rc16}, {"finite", Mod::Finite}, {"infinite", Mod::Infinite}, {"number", Mod::Number},
      {"notanumber", Mod::NotANumber}, {"normal", Mod::Normal}, {"subnormal", Mod::Subnormal}};
  return table;
}

// Memory order and scope: this machine is sequentially consistent, so they change nothing. "nc" is ld.global.nc, "l"/"r" are handled by shf.
bool is_memory_modifier(std::string_view s) {
  for (std::string_view m : {"volatile", "relaxed", "acquire", "release", "acq_rel", "seq_cst", "sc", "weak", "cta", "cluster", "gpu", "sys", "gl",
                             "nc", "unified", "mmio", "l1", "l2"})
    if (s == m) return true;
  return false;
}

std::optional<Space> parse_space(std::string_view s) {
  if (s == "global") return Space::Global;
  if (s == "shared") return Space::Shared;
  if (s == "local") return Space::Local;
  if (s == "const") return Space::Const;
  if (s == "param") return Space::Param;
  return std::nullopt;
}

std::optional<Rounding> parse_rounding(char c) {
  if (c == 'n') return Rounding::Nearest;
  if (c == 'z') return Rounding::Zero;
  if (c == 'm') return Rounding::Down;
  if (c == 'p') return Rounding::Up;
  return std::nullopt;
}

std::vector<std::string> split_dots(const std::string& s) {
  std::vector<std::string> parts;
  std::string part;
  for (char c : s + ".") {
    if (c != '.') part += c;
    else if (!part.empty()) parts.push_back(std::exchange(part, {}));
  }
  return parts;
}

uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1) / a * a; }

class Parser {
 public:
  Parser(std::vector<Token> tokens, Module& module) : tokens_(std::move(tokens)), module_(module) {}

  void run() {
    while (pos_ < tokens_.size()) top_level();
    link();
  }

 private:
  // One pair of braces: names declared inside are not visible outside, and may hide outer ones.
  struct Scope {
    std::unordered_map<std::string, int> registers;
    std::unordered_map<std::string, Variable> variables;
    std::unordered_map<std::string, int> labels;
    std::unordered_map<std::string, std::vector<std::string>> tables;  // .branchtargets
    std::vector<size_t> pending_branches;                              // instructions whose label has not been found yet
  };
  // An address that is known only when all functions and variables have been seen.
  struct Fixup {
    uint8_t* at;
    std::string symbol;
    int64_t offset;
    unsigned bytes;
    uint64_t mask;  // 0xFF00(symbol): byte 1 of the address
    int line;
  };

  std::vector<Token> tokens_;
  size_t pos_ = 0;
  Module& module_;
  Function* fn_ = nullptr;
  std::vector<Scope> scopes_;
  std::vector<Fixup> fixups_;
  Type element_;  // of the variable declared last

  // ---- tokens ----
  [[noreturn]] void fail(const std::string& what, int line = 0) const {
    std::string where = pos_ < tokens_.size() ? " near '" + tokens_[pos_].text + "'" : " at the end of the file";
    int at = line ? line : pos_ < tokens_.size() ? tokens_[pos_].line : tokens_.empty() ? 0 : tokens_.back().line;
    throw Error("PTX parse error line " + std::to_string(at) + ": " + what + (line ? "" : where));
  }
  const std::string& current() const {
    if (pos_ >= tokens_.size()) fail("unexpected end");
    return tokens_[pos_].text;
  }
  bool is(std::string_view s) const { return pos_ < tokens_.size() && tokens_[pos_].text == s; }
  bool eat(std::string_view s) {
    if (!is(s)) return false;
    ++pos_;
    return true;
  }
  void expect(std::string_view s) {
    if (!eat(s)) fail("expected '" + std::string(s) + "'");
  }
  std::string take() {
    std::string s = current();
    ++pos_;
    return s;
  }
  static bool is_number(const std::string& s) { return !s.empty() && isdigit((unsigned char)s[0]); }
  uint64_t take_integer() {
    if (!is_number(current())) fail("expected a number");
    std::string s = take();
    while (s.back() == 'U' || s.back() == 'u') s.pop_back();
    return std::stoull(s, nullptr, 0);
  }
  void skip_line() {
    int line = tokens_[pos_].line;
    while (pos_ < tokens_.size() && tokens_[pos_].line == line) ++pos_;
  }

  // ---- names ----
  int find_register(const std::string& name) const {
    for (size_t k = scopes_.size(); k--;)
      if (auto it = scopes_[k].registers.find(name); it != scopes_[k].registers.end()) return it->second;
    return -1;
  }
  const Variable* find_variable(const std::string& name) const {
    for (size_t k = scopes_.size(); k--;)
      if (auto it = scopes_[k].variables.find(name); it != scopes_[k].variables.end()) return &it->second;
    auto it = module_.variables.find(name);
    return it == module_.variables.end() ? nullptr : &it->second;
  }
  // Module-scope shared variables are placed at the end of parsing, because unsized ones follow all others; see place_unsized_shared().
  bool resolve(Operand& o) const {
    bool ok = true;
    for (Operand& item : o.list) ok &= resolve(item);
    if (o.name.empty() || o.resolved || (o.kind != Operand::Kind::Symbol && o.kind != Operand::Kind::Address)) return ok;
    const Variable* v = find_variable(o.name);
    if (!v || v->unsized) return false;
    o.space = v->space;
    o.offset += v->storage ? int64_t(v->storage) : int64_t(v->offset);
    o.resolved = true;
    return ok;
  }

  // ---- operands ----
  Operand immediate() {
    Operand o;
    bool negative = eat("-");
    if (!is_number(current())) fail("expected a number");
    std::string s = take();
    if (s.size() == 10 && s[0] == '0' && (s[1] == 'f' || s[1] == 'F')) {
      o.kind = Operand::Kind::Float32;
      o.value = std::stoull(s.substr(2), nullptr, 16) ^ (negative ? 1ull << 31 : 0);
      return o;
    }
    if (s.size() == 18 && s[0] == '0' && (s[1] == 'd' || s[1] == 'D')) {
      o.kind = Operand::Kind::Float64;
      o.value = std::stoull(s.substr(2), nullptr, 16) ^ (negative ? 1ull << 63 : 0);
      return o;
    }
    bool hex = s.size() > 1 && (s[1] == 'x' || s[1] == 'X');
    if (!hex && s.find_first_of(".eE") != std::string::npos) {
      double d = std::stod(s);
      o.kind = Operand::Kind::Float64;
      o.value = bit_cast_partial<uint64_t>(negative ? -d : d);
      return o;
    }
    while (s.back() == 'U' || s.back() == 'u') s.pop_back();
    o.kind = Operand::Kind::Immediate;
    o.value = std::stoull(s, nullptr, 0);
    if (negative) o.value = 0 - o.value;
    return o;
  }

  Operand operand_list(std::string_view close) {
    Operand o;
    o.kind = Operand::Kind::List;
    while (!eat(close)) {
      o.list.push_back(operand());
      if (!is(close)) expect(",");
    }
    return o;
  }

  Operand address() {
    Operand inner = operand();
    Operand o;
    o.kind = Operand::Kind::Address;
    o.offset = inner.offset;
    if (inner.kind == Operand::Kind::Register) o.reg = inner.reg;
    else if (inner.kind == Operand::Kind::Immediate) o.offset = int64_t(inner.value);
    else if (inner.kind == Operand::Kind::Symbol) o.name = inner.name;
    else fail("bad address");
    if (eat("+") || is("-")) o.offset += int64_t(immediate().value);
    expect("]");
    return o;
  }

  bool special_register(const std::string& s, Operand* o) {
    static const std::map<std::string_view, SpecialReg> table = {
        {"%tid", SpecialReg::Tid}, {"%ntid", SpecialReg::Ntid}, {"%ctaid", SpecialReg::Ctaid}, {"%nctaid", SpecialReg::Nctaid},
        {"%laneid", SpecialReg::LaneId}, {"%warpid", SpecialReg::WarpId}, {"%nwarpid", SpecialReg::NWarpId}, {"%gridid", SpecialReg::GridId},
        {"%lanemask_eq", SpecialReg::MaskEq}, {"%lanemask_lt", SpecialReg::MaskLt}, {"%lanemask_le", SpecialReg::MaskLe},
        {"%lanemask_gt", SpecialReg::MaskGt}, {"%lanemask_ge", SpecialReg::MaskGe}, {"%clock", SpecialReg::Clock}, {"%clock64", SpecialReg::Clock},
        {"%smid", SpecialReg::SmId}, {"%nsmid", SpecialReg::NSmId}};
    std::string base = s;
    uint8_t axis = 0;
    if (size_t dot = s.rfind('.'); dot != std::string::npos && dot + 2 == s.size()) {
      base = s.substr(0, dot);
      if (s.back() < 'x' || s.back() > 'z') return false;
      axis = uint8_t(s.back() - 'x');
    }
    auto it = table.find(base);
    if (it == table.end()) return false;
    o->kind = Operand::Kind::Special;
    o->special = it->second;
    o->axis = axis;
    return true;
  }

  Operand operand() {
    if (eat("!")) {
      Operand o = operand();
      o.negated = !o.negated;
      return o;
    }
    if (eat("{")) return operand_list("}");
    if (eat("(")) return operand_list(")");
    if (eat("[")) return address();
    if (is_number(current()) || is("-")) return immediate();
    Operand o;
    std::string s = take();
    if (s == "_") {
      if (eat("|")) o.second_reg = operand().reg;
      return o;
    }
    if (int r = find_register(s); r >= 0) {
      o.kind = Operand::Kind::Register;
      o.reg = r;
      if (eat("|")) o.second_reg = operand().reg;
      return o;
    }
    if (s[0] == '%') {
      if (!special_register(s, &o)) --pos_, fail("unknown register");
      return o;
    }
    if (!isalpha((unsigned char)s[0]) && s[0] != '_' && s[0] != '$') --pos_, fail("bad operand");
    o.kind = Operand::Kind::Symbol;
    o.name = s;
    if (is("+") && ++pos_) o.offset = int64_t(immediate().value);
    return o;
  }

  // ---- variables ----
  Variable variable(Space space) {
    Variable v;
    v.space = space;
    unsigned vector = 1;
    bool has_type = false;
    while (current()[0] == '.') {
      std::string s = take();
      if (s == ".align") v.align = unsigned(take_integer());
      else if (s == ".v2") vector = 2;
      else if (s == ".v4") vector = 4;
      else if (s == ".ptr") {  // .ptr .global .align 8: facts about the pointer that we do not need
        while (current()[0] == '.')
          if (take() == ".align") take_integer();
      } else if (s == ".attribute") {
        expect("(");
        while (!eat(")")) ++pos_;
      } else if (parse_type(std::string_view(s).substr(1), &element_)) has_type = true;
      else --pos_, fail("unknown attribute of a variable");
    }
    if (!has_type) fail("expected a type");
    v.name = take();
    uint64_t count = 1;
    while (eat("[")) {
      if (is("]")) v.unsized = true;
      else count *= take_integer();
      expect("]");
    }
    v.bytes = v.unsized ? 0 : count * element_.bytes() * vector;
    v.align = std::max(v.align, element_.bytes() * vector);
    return v;
  }

  // symbol | generic(symbol) | mask(symbol), with an optional + offset
  Operand initializer_item(uint64_t* mask) {
    *mask = ~0ull;
    Operand o;
    if (is_number(current()) || is("-")) {
      o = immediate();
      if (!eat("(")) return o;
      *mask = o.value;
      o = Operand{};
      o.name = take();
      expect(")");
    } else {
      o.name = take();
      if (o.name == "generic" && eat("(")) {
        o.name = take();
        expect(")");
      }
    }
    o.kind = Operand::Kind::Symbol;
    if (eat("+") || is("-")) o.offset = int64_t(immediate().value);
    return o;
  }

  void store_initializer(Variable& v, uint64_t* at) {
    int line = tokens_[pos_].line;
    uint64_t mask;
    Operand o = initializer_item(&mask);
    unsigned bytes = element_.bytes();
    if (*at + bytes > v.bytes) fail("initialiser is longer than the variable");
    uint64_t bits = o.value;
    if (o.kind == Operand::Kind::Symbol) {
      fixups_.push_back({v.storage + *at, o.name, o.offset, bytes, mask, line});
      bits = 0;
    } else if (element_.is_float() && element_.bits == 32 && o.kind == Operand::Kind::Float64) {
      bits = bit_cast_partial<uint32_t>(float(bit_cast_partial<double>(o.value)));
    }
    std::memcpy(v.storage + *at, &bits, bytes);
    *at += bytes;
  }

  void initializer(Variable& v) {
    uint64_t at = 0;
    if (!eat("{")) return store_initializer(v, &at);
    for (int depth = 1; depth;) {
      if (eat("{")) ++depth;
      else if (eat("}")) --depth;
      else if (!eat(",")) store_initializer(v, &at);
    }
  }

  void place_shared(Variable& v) {
    if (v.unsized) return;
    v.offset = align_up(module_.shared_bytes, v.align);
    module_.shared_bytes = v.offset + v.bytes;
  }

  void module_variable(Space space, bool is_extern) {
    Variable v = variable(space);
    if (space == Space::Shared) {
      place_shared(v);
    } else {
      if (is_extern) fail("extern variable '" + v.name + "': linking several modules is not supported");
      if (v.unsized) fail("'" + v.name + "' has no size");
      module_.storage.emplace_back(new uint8_t[v.bytes + v.align]());
      v.storage = reinterpret_cast<uint8_t*>(align_up(uint64_t(module_.storage.back().get()), v.align));
      if (eat("=")) initializer(v);
    }
    expect(";");
    module_.variables[v.name] = v;
  }

  // ---- functions ----
  std::vector<Variable> parameter_list(uint64_t* bytes) {
    std::vector<Variable> params;
    expect("(");
    while (!eat(")")) {
      if (!fn_->is_kernel && eat(".reg")) {
        params.push_back(register_parameter());
        eat(",");
        continue;
      }
      expect(".param");
      Variable v = variable(Space::Param);
      v.unsized = false;
      v.offset = align_up(*bytes, v.align);
      *bytes = v.offset + v.bytes;
      scopes_.back().variables[v.name] = v;
      params.push_back(v);
      eat(",");
    }
    return params;
  }

  Variable register_parameter() {
    Variable v;
    v.space = Space::Param;
    if (!parse_type(std::string_view(take()).substr(1), &v.type)) --pos_, fail("unknown register type");
    v.name = take();
    v.reg = int(fn_->registers++);
    scopes_.back().registers[v.name] = v.reg;
    return v;
  }

  void declare_registers() {
    while (current()[0] == '.') {
      Type t;
      std::string s = take();
      if (s != ".v2" && s != ".v4" && !parse_type(std::string_view(s).substr(1), &t)) --pos_, fail("unknown register type");
    }
    do {
      std::string name = take();
      if (eat("<")) {
        uint64_t count = take_integer();
        expect(">");
        for (uint64_t k = 0; k < count; ++k) scopes_.back().registers[name + std::to_string(k)] = int(fn_->registers++);
      } else {
        scopes_.back().registers[name] = int(fn_->registers++);
      }
    } while (eat(","));
    expect(";");
  }

  void local_variable(Space space) {
    Variable v = variable(space);
    if (space == Space::Shared) {
      place_shared(v);
      if (v.unsized) module_.variables[v.name] = v;  // so that place_unsized_shared() finds it
    } else {
      uint64_t& bytes = space == Space::Local ? fn_->local_bytes : fn_->param_bytes;
      v.offset = align_up(bytes, v.align);
      bytes = v.offset + v.bytes;
    }
    if (!v.unsized) scopes_.back().variables[v.name] = v;
    expect(";");
  }

  void label(const std::string& name) {
    if (is(".branchtargets")) {
      ++pos_;
      auto& targets = scopes_.back().tables[name];
      while (!eat(";"))
        if (!eat(",")) targets.push_back(take());
    } else if (is(".callprototype")) {
      while (!eat(";")) ++pos_;  // the callee's own declaration tells us everything
    } else {
      if (!scopes_.back().labels.emplace(name, int(fn_->body.size())).second) fail("label '" + name + "' defined twice");
    }
  }

  void open_scope() { scopes_.emplace_back(); }

  // Branches may jump to labels of this scope or of any scope around it.
  void close_scope() {
    Scope scope = std::move(scopes_.back());
    scopes_.pop_back();
    auto find_label = [&](const std::string& name) {
      auto it = scope.labels.find(name);
      return it == scope.labels.end() ? -1 : it->second;
    };
    for (size_t index : scope.pending_branches) {
      Instruction& in = fn_->body[index];
      bool found = false;
      if (in.op == Opcode::Bra) {
        in.target = find_label(in.args[0].name);
        found = in.target >= 0;
      } else if (auto table = scope.tables.find(in.args[1].name); table != scope.tables.end()) {
        for (const std::string& name : table->second) {
          in.targets.push_back(find_label(name));
          if (in.targets.back() < 0) fail("unknown label '" + name + "' in a branch table", in.line);
        }
        found = true;
      }
      if (found) continue;
      if (scopes_.empty()) fail("unknown label '" + in.args.back().name + "'", in.line);
      scopes_.back().pending_branches.push_back(index);
    }
  }

  void function_body() {
    expect("{");
    for (int depth = 1; depth;) {
      if (eat("{")) {
        ++depth;
        open_scope();
      } else if (eat("}")) {
        if (--depth) close_scope();
      } else if (eat(";")) {
        // empty statement
      } else if (eat(".reg")) {
        declare_registers();
      } else if (is(".shared") || is(".local") || is(".param")) {
        local_variable(*parse_space(take().substr(1)));
      } else if (is(".const") || is(".global")) {
        module_variable(*parse_space(take().substr(1)), false);
      } else if (is(".loc") || is(".file")) {
        skip_line();
      } else if (is(".pragma")) {
        while (!eat(";")) ++pos_;
      } else if (pos_ + 1 < tokens_.size() && tokens_[pos_ + 1].text == ":") {
        std::string name = take();
        ++pos_;
        label(name);
      } else {
        instruction();
      }
    }
  }

  // The dots of a mnemonic: types, spaces, rounding, vector size, modifiers.
  void decode_mnemonic(Instruction& in) {
    std::vector<std::string> parts = split_dots(in.text);
    auto op = opcodes().find(parts[0]);
    if (op == opcodes().end()) fail("unsupported instruction '" + in.text + "'", in.line);
    in.op = op->second;
    bool have_type = false, have_space = false;
    for (size_t k = 1; k < parts.size(); ++k) {
      const std::string& s = parts[k];
      Type t;
      if (parse_type(s, &t)) {
        (have_type ? in.type2 : in.type) = t;
        if (!have_type) in.type2 = t;
        have_type = true;
      } else if (auto space = parse_space(s)) {
        if (!have_space) in.space = *space;
        have_space = true;
      } else if (s.size() == 2 && s[0] == 'r' && parse_rounding(s[1])) {
        in.rounding = *parse_rounding(s[1]);
      } else if (s.size() == 3 && s[0] == 'r' && s[2] == 'i' && parse_rounding(s[1])) {
        in.rounding = *parse_rounding(s[1]);
        in.to_integer = true;
      } else if (s == "v2" || s == "v4") {
        in.vector = uint8_t(s[1] - '0');
      } else if (in.op == Opcode::Shf && (s == "l" || s == "r")) {
        in.mods.set(size_t(s == "l" ? Mod::Hi : Mod::Lo));  // the funnel shift returns the high or the low word
      } else if (auto m = modifiers().find(s); m != modifiers().end()) {
        in.mods.set(size_t(m->second));
      } else if (is_memory_modifier(s)) {
        in.mods.set(size_t(Mod::Memory));
      } else {
        fail("unknown modifier '." + s + "' in '" + in.text + "'", in.line);
      }
    }
  }

  void instruction() {
    Instruction in;
    in.line = tokens_[pos_].line;
    if (eat("@")) {
      in.guard_negated = eat("!");
      in.guard = find_register(take());
      if (in.guard < 0) --pos_, fail("unknown guard predicate");
    }
    in.text = take();
    decode_mnemonic(in);
    while (!eat(";")) {
      in.args.push_back(operand());
      if (!is(";")) expect(",");
    }
    if (in.op == Opcode::Bra || in.op == Opcode::Brx) {
      if (in.args.size() != (in.op == Opcode::Bra ? 1 : 2)) fail("wrong number of operands", in.line);
      scopes_.back().pending_branches.push_back(fn_->body.size());
    } else {
      for (Operand& o : in.args) resolve(o);  // what stays open is looked up again in link()
    }
    fn_->body.push_back(std::move(in));
  }

  void function(bool is_kernel) {
    auto owner = std::make_unique<Function>();
    fn_ = owner.get();
    fn_->is_kernel = is_kernel;
    open_scope();
    if (!is_kernel && is("(")) {
      std::vector<Variable> results = parameter_list(&fn_->param_bytes);
      if (results.size() > 1) fail("several return values are not supported");
      fn_->returns_value = !results.empty();
      if (fn_->returns_value) fn_->result = results[0];
      fn_->param_bytes = align_up(fn_->param_bytes, 16);
    }
    fn_->name = take();
    if (is("(")) fn_->params = parameter_list(&fn_->param_bytes);
    fn_->signature_bytes = fn_->param_bytes;
    while (!is("{") && !is(";")) ++pos_;  // .noreturn, .reqntid 32, ...
    if (eat(";")) fn_->is_declaration = true;
    else function_body();
    close_scope();
    auto& slot = module_.functions[fn_->name];
    if (slot && !slot->is_declaration && !fn_->is_declaration) fail("function '" + fn_->name + "' defined twice");
    if (!slot || slot->is_declaration) slot = std::move(owner);
    fn_ = nullptr;
  }

  void top_level() {
    bool is_extern = false;
    while (is(".visible") || is(".extern") || is(".weak") || is(".common")) is_extern |= take() == ".extern";
    std::string s = take();
    if (s == ".version" || s == ".target" || s == ".address_size") {
      ++pos_;
      while (eat(",")) ++pos_;
    } else if (s == ".entry") {
      function(true);
    } else if (s == ".func") {
      while (eat(".noreturn")) {
      }
      function(false);
    } else if (s == ".global" || s == ".const" || s == ".shared") {
      module_variable(*parse_space(std::string_view(s).substr(1)), is_extern);
    } else if (s == ".file" || s == ".loc") {
      --pos_;
      skip_line();
    } else if (s == ".section") {
      while (!eat("{")) ++pos_;
      while (!eat("}")) ++pos_;
    } else if (s == ".pragma") {
      while (!eat(";")) ++pos_;
    } else if (s != ";") {
      --pos_;
      fail("unexpected token at module scope");
    }
  }

  // ---- after the last token ----
  uint64_t function_address(const std::string& name) const {
    for (size_t k = 0; k < module_.function_table.size(); ++k)
      if (module_.function_table[k]->name == name) return kFunctionWindow | (k + 1) << 4;
    return 0;
  }

  void place_unsized_shared() {
    for (auto& [name, v] : module_.variables) {
      if (!v.unsized) continue;
      v.offset = align_up(module_.shared_bytes, 16);
      v.unsized = false;
    }
  }

  void link_instruction(Instruction& in) {
    if (in.op == Opcode::Bra || in.op == Opcode::Brx) return;
    for (Operand& o : in.args) {
      if (resolve(o)) continue;
      if (o.kind != Operand::Kind::Symbol) fail("unknown symbol in the operands of '" + in.text + "'", in.line);
      auto f = module_.functions.find(o.name);
      if (in.op == Opcode::Call) {
        if (f != module_.functions.end()) in.callee = f->second.get();
      } else if (f != module_.functions.end()) {
        o.kind = Operand::Kind::Immediate;
        o.value = function_address(o.name);
      } else {
        fail("unknown symbol '" + o.name + "'", in.line);
      }
    }
  }

  void link() {
    for (auto& [name, f] : module_.functions) module_.function_table.push_back(f.get());
    std::sort(module_.function_table.begin(), module_.function_table.end(), [](Function* a, Function* b) { return a->name < b->name; });
    place_unsized_shared();
    for (const Fixup& x : fixups_) {
      uint64_t address = function_address(x.symbol);
      if (!address) {
        auto v = module_.variables.find(x.symbol);
        if (v == module_.variables.end() || !v->second.storage) fail("unknown symbol '" + x.symbol + "' in an initialiser", x.line);
        address = uint64_t(v->second.storage);
      }
      address += uint64_t(x.offset);
      if (x.mask != ~0ull) address = (address & x.mask) >> __builtin_ctzll(x.mask);
      std::memcpy(x.at, &address, x.bytes);
    }
    for (Function* f : module_.function_table)
      for (Instruction& in : f->body) link_instruction(in);
  }
};

}  // namespace

bool parse_type(std::string_view name, Type* out) {
  using C = TypeClass;
  static const std::map<std::string_view, Type> table = {
      {"pred", {C::Predicate, 1}}, {"b8", {C::Bits, 8}}, {"b16", {C::Bits, 16}}, {"b32", {C::Bits, 32}}, {"b64", {C::Bits, 64}},
      {"u8", {C::Unsigned, 8}}, {"u16", {C::Unsigned, 16}}, {"u32", {C::Unsigned, 32}}, {"u64", {C::Unsigned, 64}},
      {"s8", {C::Signed, 8}}, {"s16", {C::Signed, 16}}, {"s32", {C::Signed, 32}}, {"s64", {C::Signed, 64}},
      {"f16", {C::Float, 16}}, {"f32", {C::Float, 32}}, {"f64", {C::Float, 64}}, {"f16x2", {C::Float, 16, 2}},
      {"bf16", {C::Float, 16, 1, true}}, {"bf16x2", {C::Float, 16, 2, true}}, {"u16x2", {C::Unsigned, 16, 2}}, {"s16x2", {C::Signed, 16, 2}}};
  auto it = table.find(name);
  if (it == table.end()) return false;
  *out = it->second;
  return true;
}

Module Module::parse(const std::string& ptx) {
  Module m;
  Parser(tokenize(ptx), m).run();
  return m;
}

Function* Module::find_kernel(const std::string& name) const {
  auto it = functions.find(name);
  return it == functions.end() || !it->second->is_kernel || it->second->is_declaration ? nullptr : it->second.get();
}

}  // namespace gwref
