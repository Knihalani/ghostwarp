// Instructions and operands.
#include "ptx/parser.h"

namespace gw::ptx {

using Kind = Operand::Kind;

void Parser::instruction() {
  Inst inst;
  guard(&inst);
  inst.line = peek().line;
  if (peek().kind != Token::Kind::Identifier) fail("expected an instruction, found " + describe(peek()));
  const char* const begin = peek().text.data();

  const OpInfo* info = opcode(&inst);
  if (info) {
    inst.op = info->op;
    if (inst.op == Op::Call) call_operands(&inst);
    else if (inst.op == Op::Video) video_operands(&inst, *info);
    else operands(&inst);
    if (!peek().is(';')) fail("expected ';' after the operands of " + std::string(info->name) + ", found " + describe(peek()));
    check_operands(&inst, *info);
  } else {
    // Not an instruction we know. Whoever reaches it gets an error with this text.
    while (!peek().is(';')) {
      if (peek().kind == Token::Kind::End) fail_at(inst.line, "instruction is not closed by ';'");
      lex_.take();
    }
  }
  inst.text = {begin, size_t(peek().text.data() - begin)};
  lex_.take();
  f_->code.push_back(std::move(inst));
}

// @p or @!p
void Parser::guard(Inst* inst) {
  if (!accept('@')) return;
  inst->guard_negated = accept('!');
  const Token name = expect_identifier("a predicate");
  const std::optional<Operand> p = find_register(name.text);
  if (!p || !p->is(Kind::Reg) || f_->regs[size_t(p->reg)] != Type::Pred) {
    fail_at(name.line, std::string(name.text) + " is not a predicate register");
  }
  inst->guard = p->reg;
}

// The opcode with its qualifiers and types. nullptr if anything about it is unknown or not allowed together.
const OpInfo* Parser::opcode(Inst* inst) {
  const Token name = lex_.take();
  const OpInfo* info = find_opcode(name.text);
  bool known = info != nullptr;
  if (name.text == "bar" && peek().is_directive("warp")) {
    lex_.take();
    info = find_opcode("bar.warp");
  }
  while (peek().kind == Token::Kind::Directive) {
    const Token d = lex_.take();
    if (const Type t = find_type(d.text); t != Type::None) {
      if (inst->type == Type::None) inst->type = t;
      else if (inst->type2 == Type::None) inst->type2 = t;
      else if (inst->type3 == Type::None && info && info->op == Op::Video) inst->type3 = t;
      else known = false;
      continue;
    }
    Mod m;
    if (find_mod(d.text, &m)) inst->mods.add(m);
    else known = false;
  }
  if (!known || !inst->mods.subset_of(info->mods)) return nullptr;
  if (inst->type != Type::None && !(info->types & type_bit(inst->type))) return nullptr;
  if (inst->type2 != Type::None && !(info->types2 & type_bit(inst->type2))) return nullptr;
  if (inst->type3 != Type::None && !(info->types2 & type_bit(inst->type3))) return nullptr;
  inst->vec = inst->has(Mod::V2) ? 2 : inst->has(Mod::V4) ? 4 : inst->has(Mod::V8) ? 8 : 1;
  inst->op = info->op;
  check_types(inst, *info);
  return info;
}

void Parser::check_types(Inst* inst, const OpInfo& info) const {
  const bool optional = info.op == Op::Bar || info.op == Op::Hint;
  if (info.types && inst->type == Type::None && !optional) fail_at(inst->line, std::string(info.name) + " needs a type");
  const bool optional2 = info.op == Op::Add || info.op == Op::Sub || info.op == Op::Fma;  // mixed precision
  if (info.types2 && inst->type2 == Type::None && !optional2) fail_at(inst->line, std::string(info.name) + " needs two types");
}

void Parser::operands(Inst* inst) {
  if (peek().is(';')) return;
  if (inst->op == Op::Bra) {
    inst->ops.push_back(label_operand(*inst, Kind::Label));
    return;
  }
  do {
    if (inst->op == Op::Brx && inst->ops.size() == 1) {
      inst->ops.push_back(label_operand(*inst, Kind::Table));
      continue;
    }
    inst->ops.push_back(operand());
    if (inst->ops.size() == 1 && accept('|')) {  // d|p
      const uint32_t line = peek().line;
      const Operand second = operand();
      if (!second.is(Kind::Reg) && !second.is(Kind::None)) fail_at(line, "expected a register after '|'");
      inst->dest2 = second.reg;
    }
  } while (accept(','));
}

// call{.uni} [(rets),] callee [, (args) [, prototype]]
void Parser::call_operands(Inst* inst) {
  const auto list = [&] {
    Operand v;
    v.kind = Kind::Vector;
    if (!accept('(')) return v;
    if (accept(')')) return v;
    do v.elems.push_back(operand()); while (accept(','));
    expect(')', "an argument list");
    return v;
  };
  const bool has_rets = peek().is('(');
  inst->ops.push_back(list());
  if (has_rets) expect(',', "the results of a call");

  const Token name = peek();
  if (name.kind != Token::Kind::Identifier) fail("expected a function, found " + describe(name));
  if (const Function* f = find_register(name.text) ? nullptr : find_function(name.text)) {
    lex_.take();
    Operand callee;
    callee.kind = Kind::FuncAddress;
    callee.func = f;
    inst->ops.push_back(callee);
  } else if (std::optional<Operand> pointer = named_operand(); pointer && pointer->is(Kind::Reg)) {
    inst->ops.push_back(*pointer);
  } else {
    fail_at(name.line, "undeclared function " + std::string(name.text));
  }

  inst->ops.emplace_back().kind = Kind::Vector;
  if (!accept(',')) return;
  if (peek().is('(')) {
    inst->ops.back() = list();
    if (!accept(',')) return;
  }
  inst->ops.push_back(label_operand(*inst, Kind::Prototype));
}

void Parser::check_operands(Inst* inst, const OpInfo& info) const {
  const size_t n = inst->ops.size();
  if (n < info.min_operands || n > info.max_operands) {
    const std::string wanted = info.min_operands == info.max_operands
                                   ? std::to_string(info.min_operands)
                                   : std::to_string(info.min_operands) + " to " + std::to_string(info.max_operands);
    fail_at(inst->line, std::string(info.name) + " takes " + wanted + " operands, found " + std::to_string(n));
  }
  if (inst->dest2 >= 0 && inst->op != Op::Setp && inst->op != Op::Shfl && inst->op != Op::Match && inst->op != Op::Lop3) {
    fail_at(inst->line, std::string(info.name) + " has one result");
  }
  if (inst->writes_dest()) {
    const Kind d = inst->ops[0].kind;
    if (d != Kind::Reg && d != Kind::Vector && d != Kind::None) fail_at(inst->line, "the result needs a register");
    for (const Operand& e : inst->ops[0].elems) {
      if (!e.is(Kind::Reg) && !e.is(Kind::None)) fail_at(inst->line, "the result needs registers");
    }
  }
  // The memory operand. Array elements may be written without brackets: ld.global.u32 s, a[4].
  int address = -1;
  if (inst->op == Op::Ld || inst->op == Op::Atom) address = 1;
  if (inst->op == Op::St || inst->op == Op::Red) address = 0;
  if (address < 0) return;
  Operand& a = inst->ops[size_t(address)];
  if (a.is(Kind::VarAddress)) a.kind = Kind::Memory;
  if (!a.is(Kind::Memory)) fail_at(inst->line, std::string(info.name) + " needs an address in brackets");
}

// ---- operands ----

Operand Parser::operand() {
  if (peek().is('{')) return vector_operand();
  if (peek().is('[')) return memory_operand();
  if (peek().is('!') && lex_.peek2().kind == Token::Kind::Identifier) {
    const uint32_t line = lex_.take().line;
    std::optional<Operand> p = named_operand();
    if (!p || !p->is(Kind::Reg)) fail_at(line, "'!' needs a predicate register");
    p->negated = true;
    return *p;
  }
  if (std::optional<Operand> named = named_operand()) return *named;
  return literal(constant());
}

// Registers, special registers and array elements. Other names are left to the constant expressions.
std::optional<Operand> Parser::named_operand() {
  if (peek().kind != Token::Kind::Identifier) return std::nullopt;
  const std::string_view name = peek().text;
  if (std::optional<Operand> r = find_register(name)) {
    lex_.take();
    return component(std::move(*r));
  }
  if (name == "_") {
    lex_.take();
    return Operand{};
  }
  std::vector<Special> special;
  if (find_special(name, &special)) {
    lex_.take();
    Operand v;
    v.kind = Kind::Vector;
    for (const Special& s : special) {
      Operand& e = v.elems.emplace_back();
      e.kind = Kind::Special;
      e.special = s;
    }
    return special.size() == 1 ? v.elems[0] : component(std::move(v));
  }
  if (name[0] == '%') fail("undefined register " + std::string(name));
  if (lex_.peek2().is('[') && find_variable(name)) return indexed_variable();
  return std::nullopt;
}

// v.x or v.r
Operand Parser::component(Operand v) {
  if (!v.is(Kind::Vector) || peek().kind != Token::Kind::Directive || peek().spaced || peek().text.size() != 1) return v;
  const char c = peek().text[0];
  const size_t xyzw = std::string_view("xyzw").find(c), rgba = std::string_view("rgba").find(c);
  const size_t i = std::min(xyzw, rgba);
  if (i >= v.elems.size()) fail("no such vector element: " + describe(peek()));
  lex_.take();
  return Operand(v.elems[i]);
}

// { + register | + constant | - constant }, each times `scale`
void Parser::displacement(Operand* a, uint32_t scale) {
  while (peek().is('+') || peek().is('-')) {
    const bool minus = lex_.take().is('-');
    if (peek().kind == Token::Kind::Identifier) {
      const std::optional<Operand> r = named_operand();
      if (!r || !r->is(Kind::Reg) || a->reg >= 0 || minus) fail("malformed address");
      a->reg = r->reg, a->scale = scale;
      continue;
    }
    const Const c = binary(10);      // products bind tighter than the sum
    if (!c.is_integer()) fail("malformed address");
    a->imm += int64_t((minus ? 0 - c.bits : c.bits) * scale);
  }
}

// [ register | variable | constant, displacement ]
Operand Parser::memory_operand() {
  expect('[', "'['");
  Operand a;
  a.kind = Kind::Memory;
  if (std::optional<Operand> base = named_operand()) {
    if (!base->is(Kind::Reg) && !base->is(Kind::VarAddress)) fail("malformed address");
    a = std::move(*base);
    a.kind = Kind::Memory;
  } else if (const Variable* v = peek().kind == Token::Kind::Identifier ? find_variable(peek().text) : nullptr) {
    lex_.take();
    a.var = v;
  } else {
    const Const c = constant();
    if (c.is_address() && c.var) a.var = c.var, a.imm = c.addend;
    else if (c.is_integer()) a.imm = int64_t(c.bits);
    else fail("malformed address");
  }
  displacement(&a, 1);
  expect(']', "an address");
  if (peek().is_directive("unified")) lex_.take();
  return a;
}

// a[4], a[%r1], a[%r1 + 4]: the address of an element
Operand Parser::indexed_variable() {
  Operand a;
  a.kind = Kind::VarAddress;
  a.var = find_variable(lex_.take().text);
  const uint32_t stride = a.var->stride;
  expect('[', "an array");
  if (peek().kind == Token::Kind::Identifier) {
    const std::optional<Operand> r = named_operand();
    if (!r || !r->is(Kind::Reg)) fail("malformed array index");
    a.reg = r->reg, a.scale = stride;
  } else {
    a.imm = constant_int("an array index") * stride;
  }
  displacement(&a, stride);
  expect(']', "an array index");
  return a;
}

Operand Parser::vector_operand() {
  Operand v;
  v.kind = Kind::Vector;
  expect('{', "'{'");
  do {
    v.elems.push_back(operand());
    if (v.elems.back().is(Kind::Vector)) fail("vectors do not nest");
  } while (accept(','));
  expect('}', "vector elements");
  return v;
}

// The operand is completed by resolve_labels() once all labels are known.
Operand Parser::label_operand(const Inst& inst, Kind kind) {
  const Token name = expect_identifier("a label");
  label_uses_.push_back({{scopes_.back().id, name.text}, name.line, uint32_t(f_->code.size()), uint32_t(inst.ops.size()), -1});
  Operand o;
  o.kind = kind;
  return o;
}

Operand Parser::literal(const Const& c) {
  Operand o;
  o.imm = int64_t(c.bits);
  switch (c.kind) {
    case Const::Kind::Signed:
    case Const::Kind::Unsigned: o.kind = Kind::Int; break;
    case Const::Kind::Float32: o.kind = Kind::Float32; break;
    case Const::Kind::Float64: o.kind = Kind::Float64; break;
    case Const::Kind::Address:
    case Const::Kind::MaskedAddress:
      o.kind = c.var ? Kind::VarAddress : Kind::FuncAddress;
      o.var = c.var, o.func = c.func, o.imm = c.addend;
      break;
  }
  return o;
}

}  // namespace gw::ptx
