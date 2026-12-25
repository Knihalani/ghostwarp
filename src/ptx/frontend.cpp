// Source: the parsed program and its public face.
#include "ptx/frontend.h"

#include <algorithm>
#include <set>

#include "ptx/ast.h"
#include "ptx/link.h"
#include "ptx/parser.h"

namespace gw::ptx {
namespace {

// Part of Source::hash(). Raise it whenever the same PTX lowers to different IR: the hash is a key of the disk cache.
constexpr uint64_t kLoweringVersion = 1;

GlobalVar public_view(const Variable& v) {
  GlobalVar g;
  g.name = v.name, g.size = v.size, g.align = v.align;
  g.is_const = v.space == Space::Const, g.is_extern = v.is_extern, g.is_managed = v.is_managed;
  g.init = v.init;
  for (const Variable::Reloc& r : v.relocs) {
    g.relocs.push_back({r.offset, r.function ? resolve(r.function).name : resolve(r.variable).name, r.addend, r.function != nullptr});
  }
  return g;
}

std::string message(uint32_t line, const std::string& what, size_t text, size_t texts) {
  std::string s = "line " + std::to_string(line) + ": " + what;
  if (texts > 1) s += " (text " + std::to_string(text + 1) + " of " + std::to_string(texts) + ")";
  return s;
}

void add_undefined(const Operand& o, std::set<std::string>* out) {
  if (o.func) {
    const Function& f = resolve(o.func);
    if (f.is_extern && builtin(f.name) == Builtin::None) out->insert(f.name);
  }
  if (o.var) {
    const Variable& v = resolve(o.var);
    if (v.is_extern && v.space != Space::Shared) out->insert(v.name);
  }
  for (const Operand& e : o.elems) add_undefined(e, out);
}

std::set<std::string> undefined_externs(const Ast& ast) {
  std::set<std::string> r;
  for (const auto& f : ast.functions) {
    for (const Inst& i : f->code) {
      for (const Operand& o : i.ops) add_undefined(o, &r);
    }
  }
  for (const auto& v : ast.vars) {
    for (const Variable::Reloc& reloc : v->relocs) {
      Operand o;
      o.var = reloc.variable, o.func = reloc.function;
      add_undefined(o, &r);
    }
  }
  return r;
}

}  // namespace

struct Source::Impl {
  std::unique_ptr<Ast> ast;
  std::vector<std::string> kernels;
  std::vector<GlobalVar> globals;
  std::string undefined;             // names separated by ", "
};

Source::Source(std::unique_ptr<Ast> a) : p_(new Impl{std::move(a), {}, {}, {}}) {
  for (const auto& f : p_->ast->functions) {
    if (f->is_entry && !f->is_extern && !f->definition) p_->kernels.push_back(f->name);
  }
  for (const auto& v : p_->ast->vars) {
    const bool in_memory = v->space == Space::Global || v->space == Space::Const;
    if (in_memory && !v->definition && v->type != Type::None) p_->globals.push_back(public_view(*v));
  }
  for (const std::string& name : undefined_externs(*p_->ast)) p_->undefined += (p_->undefined.empty() ? "" : ", ") + name;
}

Source::~Source() = default;

Expected<std::shared_ptr<const Source>> Source::parse(std::span<const std::string_view> texts) {
  std::vector<std::unique_ptr<std::string>> copies;  // Inst::text points into them
  std::vector<Unit> units;
  for (std::string_view text : texts) {
    copies.push_back(std::make_unique<std::string>(text));
    try {
      units.push_back(Parser(*copies.back(), uint32_t(units.size())).parse());
    } catch (const SyntaxError& e) {
      return Error{GW_ERROR_INVALID_PTX, message(e.line, e.what(), units.size(), texts.size())};
    }
  }
  std::unique_ptr<Ast> ast;
  try {
    ast = link(std::move(units));
  } catch (const LinkError& e) {
    return Error{GW_ERROR_INVALID_PTX, e.what()};
  }
  ast->texts = std::move(copies);
  ast->hash = hash_combine(ast->hash, kLoweringVersion);
  return std::shared_ptr<const Source>(std::make_shared<Source>(std::move(ast)));
}

std::span<const std::string> Source::kernels() const { return p_->kernels; }
std::span<const GlobalVar> Source::globals() const { return p_->globals; }
uint64_t Source::function_token(std::string_view name) const { return ptx::function_token(name); }
uint64_t Source::hash() const { return p_->ast->hash; }
const Ast& Source::ast() const { return *p_->ast; }

bool Source::has_unresolved_externs(std::string* names) const {
  if (names) *names = p_->undefined;
  return !p_->undefined.empty();
}

}  // namespace gw::ptx
