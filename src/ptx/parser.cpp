#include "ptx/parser.h"

#include <algorithm>
#include <cstring>

#include "base/status.h"

namespace gw::ptx {
namespace {

constexpr uint64_t kMaxVariableBytes = 1ull << 40;
constexpr uint32_t kMaxRegisters = 1u << 24;

bool is_power_of_two(uint64_t v) { return v && !(v & (v - 1)); }

}  // namespace

// ---- tokens ----

void Parser::fail_at(uint32_t line, const std::string& what) { throw SyntaxError(line, what); }
void Parser::fail(const std::string& what) const { fail_at(peek().line, what); }

std::string Parser::describe(const Token& t) {
  if (t.kind == Token::Kind::End) return "the end of the text";
  return "'" + std::string(t.kind == Token::Kind::Directive ? "." : "") + std::string(t.text.substr(0, 60)) + "'";
}

bool Parser::accept(char c) {
  if (!peek().is(c)) return false;
  lex_.take();
  return true;
}

void Parser::expect(char c, const char* after) {
  if (!accept(c)) fail(std::string("expected '") + c + "' after " + after + ", found " + describe(peek()));
}

Token Parser::expect_identifier(const char* what) {
  if (peek().kind != Token::Kind::Identifier) fail(std::string("expected ") + what + ", found " + describe(peek()));
  return lex_.take();
}

uint32_t Parser::expect_uint(const char* what) {
  if (peek().kind != Token::Kind::Integer || peek().value > UINT32_MAX) {
    fail(std::string("expected ") + what + ", found " + describe(peek()));
  }
  return uint32_t(lex_.take().value);
}

// ---- module scope ----

Unit Parser::parse() {
  while (peek().kind != Token::Kind::End) {
    if (accept(';')) continue;
    if (peek().kind != Token::Kind::Directive) fail("expected a directive, found " + describe(peek()));
    const Token d = lex_.take();
    module_directive(d);
  }
  unit_.hash = lex_.hash();
  return std::move(unit_);
}

void Parser::module_directive(const Token& d) {
  if (common_directive(d)) return;
  if (d.text == "version") {
    if (peek().kind != Token::Kind::Float64 && peek().kind != Token::Kind::Integer) fail("expected a version number");
    lex_.take();
    return;
  }
  if (d.text == "target") {
    do expect_identifier("a target"); while (accept(','));
    return;
  }
  if (d.text == "address_size") {
    if (expect_uint("an address size") != 64) fail_at(d.line, "only .address_size 64 is supported");
    return;
  }
  if (d.text == "alias") return alias();

  Linkage linkage;
  Token t = d;
  while (true) {
    if (t.text == "extern") linkage.is_extern = linkage.is_visible = true;
    else if (t.text == "visible") linkage.is_visible = true;
    else if (t.text == "weak" || t.text == "common") linkage.is_weak = linkage.is_visible = true;
    else break;
    if (peek().kind != Token::Kind::Directive) fail("expected a declaration after ." + std::string(t.text));
    t = lex_.take();
  }
  Space space;
  if (t.text == "func" || t.text == "entry") return function(t.text == "entry", linkage);
  if (is_space(t.text, &space)) return variables(space, linkage);
  if (t.text == "tex") return variables(Space::Global, linkage);  // the old way to declare a texture
  ignore_directive(t);
}

bool Parser::common_directive(const Token& d) {
  if (d.text == "loc") {             // .loc file line column [, function_name label [+ offset]] [, inlined_at file line column]
    const auto position = [&] { for (int i = 0; i < 3; i++) expect_uint("a source position"); };
    position();
    while (peek().is(',') && lex_.peek2().kind == Token::Kind::Identifier) {
      lex_.take();
      if (lex_.take().text == "inlined_at") {
        position();
      } else {
        expect_identifier("a label");
        if (accept('+')) expect_uint("an offset");
      }
    }
    return true;
  }
  if (d.text == "file") {            // .file index "name" [, timestamp, size]
    expect_uint("a file index");
    if (peek().kind == Token::Kind::String) lex_.take();
    while (accept(',')) lex_.take();
    return true;
  }
  if (d.text == "pragma") {
    do lex_.take(); while (accept(','));
    expect(';', ".pragma");
    return true;
  }
  if (d.text == "section") {         // debug information
    if (peek().kind == Token::Kind::Directive) lex_.take();
    skip_group();
    return true;
  }
  return false;
}

static void warn_unknown(const Token& d) {
  gw::log(1, "PTX line %u: unknown directive .%.*s is ignored", d.line, int(d.text.size()), d.text.data());
}

// A directive of a later PTX version. It ends at its ';' or, as many have none, with its line, but not inside brackets; outside of functions a body may follow. If
// it declared something, the first use of the name is an error.
void Parser::ignore_directive(const Token& d) {
  warn_unknown(d);
  uint32_t line = d.line;
  while (peek().kind != Token::Kind::End && !peek().is('}') && (peek().line == line || (!f_ && peek().is('{')))) {
    if (accept(';')) return;
    line = skip_group();
  }
}

// Skips a bracketed group, or a single token. Returns the line it ends in.
uint32_t Parser::skip_group() {
  const uint32_t line = peek().line;
  uint32_t last = line;
  int depth = 0;
  do {
    const Token t = lex_.take();
    if (t.kind == Token::Kind::End) fail_at(line, "bracket is not closed");
    if (t.is('{') || t.is('(') || t.is('[')) depth++;
    if (t.is('}') || t.is(')') || t.is(']')) depth--;
    last = t.line;
  } while (depth > 0);
  return last;
}

void Parser::alias() {
  const Token name = expect_identifier("a function");
  expect(',', "the name of an alias");
  const Token target = expect_identifier("a function");
  expect(';', ".alias");
  Function* f = find_function(name.text);
  if (!f) fail_at(name.line, "alias " + std::string(name.text) + " is not declared");
  if (!f->is_extern) fail_at(name.line, "alias " + std::string(name.text) + " already has a body");
  const Function* to = find_function(target.text);
  if (!to || to == f) fail_at(target.line, "undeclared function " + std::string(target.text));
  f->definition = to;
  f->is_extern = false;
}

// .attribute(.managed) or .attribute(.unified(1, 2))
void Parser::attributes(DeclType* type) {
  expect('(', ".attribute");
  while (!accept(')')) {
    if (peek().kind == Token::Kind::End) fail(".attribute is not closed");
    if (peek().is_directive("managed") && type) type->is_managed = true;
    skip_group();
  }
}

// ---- declarations ----

bool Parser::is_space(std::string_view directive, Space* out) {
  if (directive == "global") *out = Space::Global;
  else if (directive == "const") *out = Space::Const;
  else if (directive == "shared") *out = Space::Shared;
  else if (directive == "local") *out = Space::Local;
  else if (directive == "param") *out = Space::Param;
  else if (directive == "reg") *out = Space::Reg;
  else return false;
  return true;
}

// Everything between the state space and the first name.
Parser::DeclType Parser::decl_type(Space space) {
  DeclType r;
  if (space == Space::Const && accept('[')) {  // the old constant banks
    expect_uint("a bank number");
    expect(']', "a bank number");
  }
  while (peek().kind == Token::Kind::Directive) {
    const Token d = lex_.take();
    Space ignored;
    if (d.text == "align") {
      const uint32_t align = expect_uint("an alignment");
      if (!is_power_of_two(align)) fail_at(d.line, "alignment is not a power of two");
      if (!r.is_pointer) r.align = align;      // behind .ptr it describes the memory pointed to
    } else if (d.text == "ptr") {
      r.is_pointer = true;
    } else if (r.is_pointer && is_space(d.text, &ignored)) {
      // where the pointer points: no information we rely on
    } else if (d.text == "v2" || d.text == "v4") {
      r.vec = d.text == "v2" ? 2 : 4;
    } else if (d.text == "texref" || d.text == "samplerref" || d.text == "surfref") {
      r.is_opaque = true;
    } else if (d.text == "attribute") {
      attributes(&r);
    } else {
      const Type t = find_type(d.text);
      if (t == Type::None) fail_at(d.line, "unknown type or qualifier ." + std::string(d.text) + " in a declaration");
      r.type = t;
    }
  }
  if (r.type == Type::None && !r.is_opaque) fail("expected a type, found " + describe(peek()));
  return r;
}

void Parser::variables(Space space, const Linkage& linkage) {
  if (!f_ && (space == Space::Reg || space == Space::Local || space == Space::Param)) fail("registers, private variables and parameters belong into a function");
  if (space == Space::Reg) return registers();
  const DeclType type = decl_type(space);
  do variable(space, type, linkage, false); while (accept(','));
  expect(';', "a declaration");
}

// The extents in brackets behind a name. [] gives 0.
std::vector<uint64_t> Parser::dimensions() {
  std::vector<uint64_t> dims;
  while (accept('[')) {
    int64_t n = 0;
    if (!peek().is(']')) {
      n = constant_int("an array size");
      if (n < 0) fail("negative array size");
    }
    expect(']', "an array size");
    dims.push_back(uint64_t(n));
  }
  return dims;
}

Variable* Parser::variable(Space space, const DeclType& type, const Linkage& linkage, bool allow_unnamed) {
  auto owned = std::make_unique<Variable>();
  Variable* v = owned.get();
  v->space = space, v->type = type.type;
  v->is_extern = linkage.is_extern, v->is_weak = linkage.is_weak, v->is_visible = linkage.is_visible;
  v->is_managed = type.is_managed, v->is_pointer = type.is_pointer;
  v->text = text_index_;

  std::string_view name;
  v->line = peek().line;
  if (peek().kind == Token::Kind::Identifier) name = lex_.take().text;
  else if (!allow_unnamed) fail("expected a name, found " + describe(peek()));
  v->name = name;

  const uint32_t element = type.is_opaque ? 0 : bytes(type.type) * type.vec;
  if (peek().is('<')) fail("parameterized names are only supported for registers");
  std::vector<uint64_t> dims = dimensions();
  v->is_array = !dims.empty();
  v->align = std::max({type.align, element, 1u});
  if (!is_power_of_two(v->align)) fail_at(v->line, "bad alignment");
  if (type.align) v->align = type.align;
  if (type.vec > 1) dims.push_back(type.vec);
  v->is_unsized = v->is_array && dims[0] == 0;

  uint64_t size = element;
  v->stride = element;
  for (size_t i = 0; i < dims.size() - (type.vec > 1); i++) {
    if (i > 0) v->stride = uint32_t(std::min<uint64_t>(v->stride * dims[i], UINT32_MAX));
    if (__builtin_mul_overflow(size, dims[i], &size) || size > kMaxVariableBytes) fail_at(v->line, "variable is too large");
  }
  v->size = size;

  // Function-scope variables belong to the function, except those in global memory, which exist once per program.
  const bool in_function = f_ && space != Space::Global && space != Space::Const;
  if (f_) {
    if (!name.empty() && name != "_" && !scopes_.back().vars.emplace(name, v).second) fail_at(v->line, v->name + " is declared twice");
  } else {
    Variable*& slot = module_vars_[name];
    if (slot && slot->is_extern && !v->is_extern) slot->definition = v;
    else if (slot && v->is_extern) v->definition = slot;
    else if (slot) fail_at(v->line, "variable " + v->name + " is defined twice");
    if (!v->definition) slot = v;
  }
  (in_function ? f_->vars : unit_.vars).push_back(std::move(owned));

  if (accept('=')) {
    if (space != Space::Global && space != Space::Const) fail_at(v->line, "only .global and .const variables can be initialised");
    if (type.is_opaque) skip_group();
    else initializer(v, dims);
  }
  return v;
}

void Parser::registers() {
  const DeclType type = decl_type(Space::Reg);
  do {
    const Token name = expect_identifier("a register");
    RegisterDecl r{type.type, 0, 1, type.vec, false};
    if (accept('<')) {
      r.count = expect_uint("a number of registers");
      r.is_range = true;
      expect('>', "a number of registers");
    }
    if (r.count > kMaxRegisters || f_->regs.size() > kMaxRegisters) fail_at(name.line, "too many registers");
    r.first = add_registers(r.type, r.count * r.vec);
    if (!scopes_.back().regs.emplace(name.text, r).second) fail_at(name.line, std::string(name.text) + " is declared twice");
  } while (accept(','));
  expect(';', "a register declaration");
}

int32_t Parser::add_registers(Type type, uint32_t count) {
  const size_t first = f_->regs.size();
  f_->regs.resize(first + count, type);
  return int32_t(first);
}

// ---- initialisers ----

void Parser::initializer(Variable* v, const std::vector<uint64_t>& dims) {
  if (v->is_extern) fail("an .extern variable cannot be initialised");
  masked_bytes_.clear();
  v->init.assign(v->size, 0);
  if (dims.empty()) {
    if (accept('{')) {
      initial_value(v, 0);
      expect('}', "an initial value");
    } else {
      initial_value(v, 0);
    }
  } else {
    const uint64_t count = initializer_level(v, dims, 0, 0);
    if (v->is_unsized) {
      v->size = count * v->stride;
      v->is_unsized = false;
      v->init.resize(v->size);
    }
  }
  join_masked_bytes(v);
  if (v->relocs.empty() && std::all_of(v->init.begin(), v->init.end(), [](char c) { return c == 0; })) v->init.clear();
}

// One braced list. Returns the number of elements given.
uint64_t Parser::initializer_level(Variable* v, const std::vector<uint64_t>& dims, size_t level, uint64_t offset) {
  uint64_t step = bytes(v->type);
  for (size_t i = level + 1; i < dims.size(); i++) step *= dims[i];
  expect('{', "'='");
  uint64_t n = 0;
  const bool grows = level == 0 && v->is_unsized;
  while (!peek().is('}')) {
    if (!grows && n == dims[level]) fail("too many initial values");
    const uint64_t at = offset + n * step;
    if (grows) {
      if (at + step > kMaxVariableBytes) fail("variable is too large");
      v->init.resize(at + step);
    }
    if (level + 1 < dims.size()) initializer_level(v, dims, level + 1, at);
    else initial_value(v, at);
    n++;
    if (!accept(',')) break;
  }
  expect('}', "initial values");
  return n;
}

void Parser::initial_value(Variable* v, uint64_t offset) {
  const uint32_t line = peek().line;
  const Const c = constant();
  const uint32_t size = bytes(v->type);
  uint64_t raw = c.bits;
  switch (c.kind) {
    case Const::Kind::MaskedAddress:
      if (size != 1) fail_at(line, "a mask() of an address initialises one byte");
      masked_bytes_.push_back({offset, c});
      return;
    case Const::Kind::Address:
      if (size != 8) fail_at(line, "an address needs an element of 8 bytes");
      v->relocs.push_back({offset, c.var, c.func, c.addend});
      return;
    default: break;
  }
  if (v->type == Type::F64) {
    const double d = c.as_double();
    if (c.kind != Const::Kind::Float64) std::memcpy(&raw, &d, 8);
  } else if (v->type == Type::F32) {
    const float f = float(c.as_double());
    if (c.kind != Const::Kind::Float32) raw = 0, std::memcpy(&raw, &f, 4);
  } else if (c.is_float()) {
    fail_at(line, "floating-point value for a variable of type ." + std::string(ptx::name(v->type)));
  }
  std::memcpy(v->init.data() + offset, &raw, std::min(size, 8u));
}

// LLVM writes tables of bytes that contain addresses as 0xFF(sym), 0xFF00(sym), ... : eight neighbours make one address.
void Parser::join_masked_bytes(Variable* v) {
  for (size_t i = 0; i < masked_bytes_.size(); i += 8) {
    const Const& first = masked_bytes_[i].value;
    const uint64_t offset = masked_bytes_[i].offset;
    for (size_t k = 0; k < 8; k++) {
      const bool fits = i + k < masked_bytes_.size() && masked_bytes_[i + k].offset == offset + k &&
                        masked_bytes_[i + k].value.mask_shift == 8 * k && masked_bytes_[i + k].value.var == first.var &&
                        masked_bytes_[i + k].value.func == first.func && masked_bytes_[i + k].value.addend == first.addend;
      if (!fits) fail_at(v->line, "initialiser of " + v->name + " uses part of an address: only all 8 bytes in order are supported");
    }
    v->relocs.push_back({offset, first.var, first.func, first.addend});
  }
}

// ---- functions ----

std::vector<Formal> Parser::formals() {
  std::vector<Formal> r;
  expect('(', "a function");
  if (accept(')')) return r;
  do r.push_back(formal()); while (accept(','));
  expect(')', "the parameters");
  return r;
}

Formal Parser::formal() {
  Space space = Space::Param;
  const Token d = peek();
  if (d.kind != Token::Kind::Directive || !is_space(d.text, &space) || (space != Space::Param && space != Space::Reg)) {
    fail("expected .param or .reg, found " + describe(d));
  }
  lex_.take();
  const DeclType type = decl_type(space);
  Formal r;
  r.type = type.type;
  if (space == Space::Param) {
    r.var = variable(space, type, {}, true);
    r.size = uint32_t(std::min<uint64_t>(r.var->size, UINT32_MAX)), r.align = r.var->align;
    return r;
  }
  const Token name = expect_identifier("a register");
  if (type.vec > 1) fail_at(name.line, "vector registers cannot be parameters");
  r.size = r.align = bytes(type.type);
  r.reg = add_registers(type.type, 1);
  const RegisterDecl declared{type.type, r.reg, 1, 1, false};
  if (!scopes_.back().regs.emplace(name.text, declared).second) fail_at(name.line, std::string(name.text) + " is declared twice");
  return r;
}

void Parser::function(bool is_entry, const Linkage& linkage) {
  auto owned = std::make_unique<Function>();
  Function* f = f_ = owned.get();
  f->is_entry = is_entry, f->text = text_index_, f->line = peek().line;
  f->is_visible = linkage.is_visible || is_entry, f->is_weak = linkage.is_weak;
  scopes_.clear(), scope_parent_.clear(), labels_.clear(), label_uses_.clear();
  push_scope();

  while (peek().kind == Token::Kind::Directive) {
    const Token d = lex_.take();
    if (d.text == "attribute") attributes(nullptr);
    else if (d.text != "noreturn") fail_at(d.line, "unknown function qualifier ." + std::string(d.text));
  }
  if (!is_entry && peek().is('(')) f->rets = formals();
  const Token name = expect_identifier("the name of a function");
  f->name = name.text;
  if (peek().is('(')) f->params = formals();
  function_directives(f);

  Function*& slot = module_functions_[name.text];
  const bool has_body = peek().is('{');
  if (slot && has_body && !slot->is_extern) fail_at(name.line, "function " + f->name + " is defined twice");
  f->is_extern = !has_body;
  if (slot && has_body) slot->definition = f;
  else if (slot) f->definition = slot;
  if (!f->definition) slot = f;
  unit_.functions.push_back(std::move(owned));

  if (has_body) body();
  else expect(';', "a function declaration");
  f_ = nullptr;
}

void Parser::function_directives(Function* f) {
  const auto extents = [&](uint32_t* out) {
    out[0] = expect_uint("a block size"), out[1] = out[2] = 1;
    for (int i = 1; i < 3 && accept(','); i++) out[i] = expect_uint("a block size");
  };
  while (peek().kind == Token::Kind::Directive) {
    const Token d = lex_.take();
    if (d.text == "maxntid") {
      extents(f->max_block);
    } else if (d.text == "reqntid") {
      extents(f->required_block);
    } else if (d.text == "pragma" || d.text == "attribute") {
      if (d.text == "pragma") common_directive(d);
      else attributes(nullptr);
    } else {
      static constexpr std::string_view kWithoutEffect[] = {"noreturn", "maxnreg", "minnctapersm", "maxnctapersm", "reqnctapercluster", "maxclusterrank",
                                                            "blocksareclusters", "abi_preserve", "abi_preserve_control", "language"};
      if (std::find(std::begin(kWithoutEffect), std::end(kWithoutEffect), d.text) == std::end(kWithoutEffect)) warn_unknown(d);
      while (!peek().is('{') && !peek().is(';') && peek().kind != Token::Kind::Directive && peek().kind != Token::Kind::End) skip_group();
    }
  }
}

void Parser::push_scope() {
  Scope s;
  s.id = uint32_t(scope_parent_.size());
  scope_parent_.push_back(scopes_.empty() ? s.id : scopes_.back().id);
  scopes_.push_back(std::move(s));
}

void Parser::body() {
  const uint32_t line = peek().line;
  expect('{', "a function");
  while (!accept('}')) {
    if (peek().kind == Token::Kind::End) fail_at(line, "the body of " + f_->name + " is not closed");
    statement();
  }
  resolve_labels();
}

void Parser::statement() {
  const Token& t = peek();
  if (accept(';')) return;
  if (t.is('{')) return block();
  if (t.is('@')) return instruction();
  if (t.kind == Token::Kind::Identifier) {
    if (lex_.peek2().is(':')) {
      const Token name = lex_.take();
      lex_.take();
      return labelled(name);
    }
    return instruction();
  }
  if (t.kind != Token::Kind::Directive) fail("expected an instruction, found " + describe(t));
  const Token d = lex_.take();
  Space space;
  if (is_space(d.text, &space)) return variables(space, {});
  if (!common_directive(d)) ignore_directive(d);
}

void Parser::block() {
  const uint32_t line = lex_.take().line;
  push_scope();
  while (!accept('}')) {
    if (peek().kind == Token::Kind::End) fail_at(line, "'{' is not closed");
    statement();
  }
  scopes_.pop_back();
}

// ---- labels ----

void Parser::define_label(const Token& name, Label label) {
  if (!labels_.emplace(LabelName{scopes_.back().id, name.text}, label).second) {
    fail_at(name.line, "label " + std::string(name.text) + " is defined twice");
  }
}

// Behind `name:`, a table of labels, a prototype, or just the next instruction.
void Parser::labelled(const Token& name) {
  if (peek().is_directive("branchtargets")) return branch_targets(name);
  if (peek().is_directive("calltargets")) return call_targets(name);
  if (peek().is_directive("callprototype")) return call_prototype(name);
  define_label(name, {Operand::Kind::Label, uint32_t(f_->code.size())});
}

void Parser::branch_targets(const Token& name) {
  lex_.take();
  const uint32_t table = uint32_t(f_->branch_tables.size());
  uint32_t n = 0;
  if (!peek().is(';')) {
    do {
      const Token target = expect_identifier("a label");
      label_uses_.push_back({{scopes_.back().id, target.text}, target.line, 0, n++, int32_t(table)});
    } while (accept(','));
  }
  expect(';', "a list of labels");
  f_->branch_tables.emplace_back(n);
  define_label(name, {Operand::Kind::Table, table});
}

// A list of functions says no more than their common prototype: a token that belongs to another function cannot occur.
void Parser::call_targets(const Token& name) {
  lex_.take();
  Prototype p;
  bool first = true;
  do {
    const Token target = expect_identifier("a function");
    const Function* f = find_function(target.text);
    if (!f) fail_at(target.line, "undeclared function " + std::string(target.text));
    if (first) p.rets = f->rets, p.params = f->params;
    first = false;
  } while (accept(','));
  expect(';', "a list of functions");
  f_->prototypes.push_back(std::move(p));
  define_label(name, {Operand::Kind::Prototype, uint32_t(f_->prototypes.size() - 1)});
}

// name: .callprototype (.param .b32 _) _ (.param .b64 _, .param .align 8 .b8 _[16]) .noreturn;
void Parser::call_prototype(const Token& name) {
  lex_.take();
  Prototype p;
  push_scope();                      // the names mean nothing
  if (peek().is('(')) p.rets = formals();
  expect_identifier("'_'");
  if (peek().is('(')) p.params = formals();
  scopes_.pop_back();
  Function ignored;
  function_directives(&ignored);
  expect(';', "a prototype");
  f_->prototypes.push_back(std::move(p));
  define_label(name, {Operand::Kind::Prototype, uint32_t(f_->prototypes.size() - 1)});
}

void Parser::resolve_labels() {
  for (const LabelUse& use : label_uses_) {
    LabelName key = use.name;
    auto it = labels_.find(key);
    while (it == labels_.end() && scope_parent_[key.scope] != key.scope) {
      key.scope = scope_parent_[key.scope];
      it = labels_.find(key);
    }
    if (it == labels_.end()) fail_at(use.line, "undefined label " + std::string(use.name.name));
    const Label& label = it->second;
    if (use.table >= 0) {
      if (label.kind != Operand::Kind::Label) fail_at(use.line, std::string(use.name.name) + " is not a branch target");
      f_->branch_tables[size_t(use.table)][use.operand] = label.index;
    } else {
      Operand& o = f_->code[use.inst].ops[use.operand];
      if (label.kind != o.kind) fail_at(use.line, "label " + std::string(use.name.name) + " cannot be used here");
      o.imm = label.index;
    }
  }
}

// ---- names ----

const Parser::RegisterDecl* Parser::find_register_decl(std::string_view name, uint32_t* index) const {
  // Where the number of %r17 begins. A register called %r<n> never has a leading zero in its number.
  size_t digits = name.size();
  while (digits > 1 && name[digits - 1] >= '0' && name[digits - 1] <= '9') digits--;
  *index = 0;
  for (size_t s = scopes_.size(); s-- > 0;) {
    const auto& regs = scopes_[s].regs;
    if (const auto it = regs.find(name); it != regs.end() && !it->second.is_range) return &it->second;
    for (size_t split = digits; split < name.size(); split++) {
      if (name[split] == '0' && split + 1 < name.size()) continue;
      const auto it = regs.find(name.substr(0, split));
      if (it == regs.end() || !it->second.is_range) continue;
      uint64_t n = 0;
      for (char c : name.substr(split)) n = std::min<uint64_t>(n * 10 + uint64_t(c - '0'), UINT32_MAX);
      if (n >= it->second.count) continue;
      *index = uint32_t(n);
      return &it->second;
    }
  }
  return nullptr;
}

std::optional<Operand> Parser::find_register(std::string_view name) const {
  uint32_t index;
  const RegisterDecl* r = find_register_decl(name, &index);
  if (!r) return std::nullopt;
  const auto reg = [&](uint32_t element) {
    Operand o;
    o.kind = Operand::Kind::Reg;
    o.reg = r->first + int32_t(index * r->vec + element);
    return o;
  };
  if (r->vec == 1) return reg(0);
  Operand v;
  v.kind = Operand::Kind::Vector;
  for (uint32_t i = 0; i < r->vec; i++) v.elems.push_back(reg(i));
  return v;
}

const Variable* Parser::find_variable(std::string_view name) const {
  for (size_t s = scopes_.size(); s-- > 0;) {
    const auto it = scopes_[s].vars.find(name);
    if (it != scopes_[s].vars.end()) return it->second;
  }
  const auto it = module_vars_.find(name);
  return it == module_vars_.end() ? nullptr : it->second;
}

Function* Parser::find_function(std::string_view name) const {
  const auto it = module_functions_.find(name);
  return it == module_functions_.end() ? nullptr : it->second;
}

}  // namespace gw::ptx
