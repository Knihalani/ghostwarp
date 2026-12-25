#include "ptx/link.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

#include "base/types.h"

namespace gw::ptx {
namespace {

// Symbols of one kind (variables or functions) that all texts can see.
template <class S> class SymbolTable {
 public:
  // Makes s stand for the symbol of that name seen before, or the other way round.
  void add(S* s) {
    S*& known = by_name_[s->name];
    if (!known) {
      known = s;
    } else if (known->is_extern && !s->is_extern) {
      known->definition = s;
      known = s;
    } else if (s->is_extern || s->is_weak) {
      s->definition = known;
    } else if (known->is_weak) {
      known->definition = s;
      known = s;
    } else {
      throw LinkError("line " + std::to_string(s->line) + ": " + s->name + " is defined in two texts");
    }
  }

 private:
  std::unordered_map<std::string, S*> by_name_;
};

// Symbols only one text can see keep their name unless somebody else has it.
class Names {
 public:
  void reserve(const std::string& name) { used_.insert(name); }
  void make_unique(std::string* name) {
    if (used_.insert(*name).second) return;
    for (int i = 1;; i++) {
      std::string candidate = *name + "$" + std::to_string(i);
      if (used_.insert(candidate).second) {
        *name = std::move(candidate);
        return;
      }
    }
  }

 private:
  std::unordered_set<std::string> used_;
};

// A declaration whose text also has the definition. (An alias points to a function of another name and is a symbol of its own.)
template <class S> bool redundant(const S& s) { return s.definition && s.definition->name == s.name; }

template <class S> void join(const std::vector<std::unique_ptr<S>>& symbols) {
  SymbolTable<S> table;
  Names names;
  for (const auto& s : symbols) {
    if (!s->is_visible || redundant(*s)) continue;
    names.reserve(s->name);
    table.add(s.get());
  }
  for (const auto& s : symbols) {
    if (!s->is_visible && !redundant(*s)) names.make_unique(&s->name);
  }
}

// The functions whose tokens can occur in a register or in memory. Tokens are hashes: two of them must not be equal.
std::vector<const Function*> collect_address_taken(const std::vector<Unit>& units) {
  std::vector<const Function*> r;
  for (const Unit& u : units) {
    for (const Function* f : u.address_taken) r.push_back(&resolve(f));
  }
  std::sort(r.begin(), r.end(), [](const Function* a, const Function* b) { return a->name < b->name; });
  r.erase(std::unique(r.begin(), r.end()), r.end());
  std::unordered_map<uint64_t, const Function*> tokens;
  for (const Function* f : r) {
    const Function*& known = tokens[function_token(f->name)];
    if (known) throw LinkError("the address tokens of " + known->name + " and " + f->name + " collide; rename one of them");
    known = f;
  }
  return r;
}

}  // namespace

std::unique_ptr<Ast> link(std::vector<Unit> units) {
  auto ast = std::make_unique<Ast>();
  for (Unit& u : units) {
    for (auto& v : u.vars) ast->vars.push_back(std::move(v));
    for (auto& f : u.functions) ast->functions.push_back(std::move(f));
    ast->hash = hash_combine(ast->hash, u.hash);
  }
  // An undefined function is known to all texts, whether it says .extern or not.
  for (const auto& f : ast->functions) f->is_visible |= f->is_extern;
  join(ast->vars);
  join(ast->functions);
  for (const auto& f : ast->functions) {
    // Replaced declarations have the name of their definition; an alias is found under its own.
    ast->by_name.emplace(f->name, &resolve(f.get()));
  }
  ast->address_taken = collect_address_taken(units);
  return ast;
}

Builtin builtin(std::string_view name) {
  if (name == "vprintf") return Builtin::Vprintf;
  if (name == "malloc") return Builtin::Malloc;
  if (name == "free") return Builtin::Free;
  if (name == "__assertfail" || name == "__assert_fail") return Builtin::AssertFail;
  if (name == "__cxa_pure_virtual" || name == "__cxa_deleted_virtual") return Builtin::PureVirtual;
  if (name.starts_with("__gw_") || name.starts_with("__nv_")) return Builtin::Math;
  return Builtin::None;
}

}  // namespace gw::ptx
