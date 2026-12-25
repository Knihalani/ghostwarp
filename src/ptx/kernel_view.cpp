#include "ptx/kernel_view.h"

#include <algorithm>
#include <functional>
#include <unordered_set>

#include "ptx/flush.h"
#include "ptx/link.h"
#include "ptx/math_names.h"

namespace gw::ptx {
namespace {

[[noreturn]] void fail(gwResult code, const Inst& inst, const std::string& why) {
  std::string text(inst.text.substr(0, 120));
  std::replace(text.begin(), text.end(), '\n', ' ');
  std::string s = "line " + std::to_string(inst.line) + ": ";
  s += inst.op == Op::Unsupported ? "unsupported instruction " + text : why.empty() ? "unsupported: " + text : why + ": " + text;
  throw KernelError(code, s);
}

const Function* called_function(const Inst& inst) {
  return inst.op == Op::Call && inst.ops[1].is(Operand::Kind::FuncAddress) ? &resolve(inst.ops[1].func) : nullptr;
}

const Prototype* called_prototype(const Function& f, const Inst& inst) {
  if (inst.op != Op::Call || inst.ops.size() < 4) return nullptr;
  return &f.prototypes[size_t(inst.ops[3].imm)];
}

// Depth-first search over the calls.
class Reach {
 public:
  explicit Reach(KernelView* view) : view_(*view) {}

  void visit(const Function& f) {
    if (done_.count(&f)) {
      if (active_.count(&f)) view_.is_recursive = true;
      return;
    }
    done_.insert(&f);
    active_.insert(&f);
    view_.functions.push_back(&f);
    for (const Inst& inst : f.code) {
      if (const Function* callee = called_function(inst)) {
        if (!callee->is_extern) visit(*callee);
      } else if (const Prototype* p = called_prototype(f, inst)) {
        for (const Function* target : view_.targets(*p)) visit(*target);
      }
    }
    active_.erase(&f);
  }

 private:
  KernelView& view_;
  std::unordered_set<const Function*> done_, active_;
};

void for_each_variable(const Operand& o, const std::function<void(const Variable&)>& f) {
  if (o.var) f(resolve(o.var));
  for (const Operand& e : o.elems) for_each_variable(e, f);
}

// Shared variables get their place in the order in which the code mentions them.
void lay_out_shared(KernelView* view) {
  uint32_t dynamic_align = 16;
  uint64_t at = 0;
  for (const Function* f : view->functions) {
    for (const Inst& inst : f->code) {
      for (const Operand& o : inst.ops) {
        for_each_variable(o, [&](const Variable& v) {
          if (v.space != Space::Shared) return;
          if (v.is_unsized) {
            dynamic_align = std::max(dynamic_align, v.align);
            return;
          }
          if (view->shared_offsets.count(&v)) return;
          at = align_up(at, v.align);
          if (at + v.size > UINT32_MAX / 2) fail_invalid(inst, "too much shared memory");
          view->shared_offsets[&v] = uint32_t(at);
          at += v.size;
        });
      }
    }
  }
  // Dynamic shared memory starts at align16(static_shared). A larger alignment is achieved by padding the static part.
  view->static_shared = dynamic_align > 16 ? uint32_t(align_up(at, dynamic_align)) : uint32_t(at);
}

void lay_out_params(KernelView* view) {
  uint64_t at = 0;
  for (const Formal& p : view->kernel->params) {
    ParamInfo info;
    info.size = p.size, info.align = std::max(1u, p.align);
    at = align_up(at, info.align);
    info.offset = uint32_t(at);
    at += info.size;
    if (at > UINT32_MAX / 2) throw KernelError(GW_ERROR_INVALID_PTX, view->kernel->name + ": parameters are too large");
    view->params.push_back(info);
  }
  view->param_bytes = uint32_t(at);
}

// How the kernel uses its parameters: which of them are addresses, which are signed. A heuristic over the instructions of the entry,
// good enough for messages, traces and foreign-function interfaces; nothing that must be right depends on it.
class ParamKinds {
 public:
  explicit ParamKinds(KernelView* view) : view_(*view), f_(*view->kernel) {}

  void run() {
    param_of_.assign(f_.regs.size(), -1);
    is_address_.assign(f_.regs.size(), false);
    is_signed_.assign(f_.regs.size(), false);
    find_loads();
    while (propagate()) {}
    for (size_t i = 0; i < view_.params.size(); i++) view_.params[i].kind = declared_kind(f_.params[i]);
    for (size_t i : floats_) view_.params[i].kind = ParamKind::Float;
    for (size_t r = 0; r < f_.regs.size(); r++) {
      if (param_of_[r] < 0) continue;
      ParamInfo& p = view_.params[size_t(param_of_[r])];
      if (p.kind != ParamKind::UInt) continue;
      if (is_address_[r] && p.size == 8) p.kind = ParamKind::Pointer;
      else if (is_signed_[r]) p.kind = ParamKind::Int;
    }
  }

 private:
  static ParamKind declared_kind(const Formal& p) {
    if (p.var && p.var->is_array) return ParamKind::Bytes;
    if (p.var && p.var->is_pointer && p.size == 8) return ParamKind::Pointer;
    if (is_float(p.type)) return ParamKind::Float;
    return is_signed(p.type) ? ParamKind::Int : ParamKind::UInt;
  }

  void find_loads() {
    for (const Inst& inst : f_.code) {
      if (inst.op != Op::Ld || inst.vec > 1 || !inst.ops[0].is(Operand::Kind::Reg)) continue;
      const Operand& a = inst.ops[1];
      if (!a.var || a.imm || a.reg >= 0) continue;
      for (size_t i = 0; i < f_.params.size(); i++) {
        if (f_.params[i].var != a.var) continue;
        param_of_[size_t(inst.ops[0].reg)] = int(i);
        if (is_float(inst.type) && !a.var->is_array) floats_.push_back(i);
      }
    }
  }

  bool mark(const Operand& o) {
    if (!o.is(Operand::Kind::Reg) || is_address_[size_t(o.reg)]) return false;
    return is_address_[size_t(o.reg)] = true;
  }

  // An address is what a load or store uses, and what such a register was computed from.
  bool propagate() {
    bool changed = false;
    for (const Inst& inst : f_.code) {
      const auto operand = [&](size_t i) -> const Operand& { return inst.ops[i]; };
      for (const Operand& o : inst.ops) {
        const Space space = inst.space();
        const bool flat = space == Space::Generic || space == Space::Global || space == Space::Const;
        if (!o.is(Operand::Kind::Memory) || o.reg < 0 || !flat) continue;
        Operand base = o;
        base.kind = Operand::Kind::Reg;
        changed |= mark(base);
      }
      if (inst.op == Op::Cvta) changed |= mark(operand(1));
      if (inst.ops.size() > 2) note_signed(inst);
      if (!inst.writes_dest() || !operand(0).is(Operand::Kind::Reg) || !is_address_[size_t(operand(0).reg)]) continue;
      switch (inst.op) {
        case Op::Mov: changed |= mark(operand(1)); break;
        case Op::Add:
          // base + offset: the base is the operand that is known to be one, else the first register
          if (operand(2).is(Operand::Kind::Reg) && (is_address_[size_t(operand(2).reg)] || !operand(1).is(Operand::Kind::Reg))) {
            changed |= mark(operand(2));
          } else {
            changed |= mark(operand(1));
          }
          break;
        case Op::Sub: changed |= mark(operand(1)); break;
        case Op::Mad: changed |= mark(operand(3)); break;
        case Op::Selp: changed |= mark(operand(1)), changed |= mark(operand(2)); break;
        default: break;
      }
    }
    return changed;
  }

  void note_signed(const Inst& inst) {
    if (!is_signed(inst.type) || inst.op == Op::Add || inst.op == Op::Sub || inst.op == Op::Cvt) return;
    for (size_t i = 1; i < inst.ops.size(); i++) {
      if (inst.ops[i].is(Operand::Kind::Reg)) is_signed_[size_t(inst.ops[i].reg)] = true;
    }
  }

  KernelView& view_;
  const Function& f_;
  std::vector<int> param_of_;
  std::vector<bool> is_address_, is_signed_;
  std::vector<size_t> floats_;       // parameters loaded as a floating-point number
};

bool computes_with(const Inst& inst, Type type) {
  switch (inst.op) {
    case Op::Ld: case Op::St: case Op::Mov: case Op::Selp: return false;
    case Op::Call: {
      const Function* const f = called_function(inst);
      if (!f || !f->is_extern || builtin(f->name) != Builtin::Math) return false;
      const std::optional<MathSignature> s = math_signature(f->name, unsigned(f->params.size()), !f->rets.empty());
      return s && (s->result == type || std::count(s->args.begin(), s->args.end(), type));
    }
    default: return (inst.type != Type::None && element(inst.type) == type) || (inst.type2 != Type::None && element(inst.type2) == type);
  }
}

}  // namespace

bool computes_with(const KernelView& view, Type type) {
  return std::any_of(view.functions.begin(), view.functions.end(), [&](const Function* f) {
    return std::any_of(f->code.begin(), f->code.end(), [&](const Inst& i) { return computes_with(i, type); });
  });
}

void fail_unsupported(const Inst& inst, const std::string& why) { fail(GW_ERROR_NOT_SUPPORTED, inst, why); }
void fail_invalid(const Inst& inst, const std::string& why) { fail(GW_ERROR_INVALID_PTX, inst, why); }

std::vector<const Function*> KernelView::targets(const Prototype& p) const {
  std::vector<const Function*> r;
  for (const Function* f : ast->address_taken) {
    if (!f->is_extern && !f->is_entry && compatible(p, *f)) r.push_back(f);
  }
  return r;
}

KernelView view_kernel(const Ast& ast, std::string_view kernel) {
  const Function* f = ast.find(kernel);
  if (!f || !f->is_entry || f->is_extern) {
    throw KernelError(GW_ERROR_NOT_FOUND, "no kernel named " + std::string(kernel));
  }
  KernelView view;
  view.ast = &ast, view.kernel = f;
  Reach(&view).visit(*f);
  lay_out_shared(&view);
  lay_out_params(&view);
  ParamKinds(&view).run();
  return view;
}

KernelInfo basic_info(const KernelView& view) {
  KernelInfo info;
  info.name = view.kernel->name;
  info.params = view.params;
  info.param_bytes = view.param_bytes;
  info.static_shared = view.static_shared;
  std::copy(std::begin(view.kernel->max_block), std::end(view.kernel->max_block), info.max_block);
  std::copy(std::begin(view.kernel->required_block), std::end(view.kernel->required_block), info.required_block);
  info.uses_recursion = view.is_recursive;
  info.uses_f64 = computes_with(view, Type::F64);
  info.uses_f16 = computes_with(view, Type::F16);
  info.ftz = choose_ftz_mode(view);
  return info;
}

}  // namespace gw::ptx
