#include "vec/tile.h"

#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Module.h>

using namespace llvm;

namespace gw::vec {
namespace {

struct OpName { TileOp op; StringLiteral name; bool indexed; };
constexpr OpName kNames[] = {
    {TileOp::Thread, "thread", false}, {TileOp::Lane, "lane", false}, {TileOp::Private, "private", false}, {TileOp::All, "all", false},
    {TileOp::Clip, "clip", false}, {TileOp::Rows, "rows", false}, {TileOp::Strip, "strip", false}, {TileOp::State, "state", false}, {TileOp::Park, "park", true},
    {TileOp::Save, "save", true}, {TileOp::Restore, "restore", true}, {TileOp::Contribute, "contribute", false}, {TileOp::Total, "total", true},
    {TileOp::Count, "count", false}, {TileOp::Yield, "yield", false}, {TileOp::Give, "give", false}, {TileOp::Peer, "peer", false},
    {TileOp::Members, "members", false}, {TileOp::Yes, "yes", false}, {TileOp::Same, "same", false}};

}  // namespace

FunctionType* tile_type(LLVMContext& ctx) {
  Type* p = PointerType::getUnqual(ctx);
  Type* i = Type::getInt32Ty(ctx);
  SmallVector<Type*, kTileArgs> args(kTileArgs, i);
  for (unsigned a = kLaunchArg; a <= kAuxArg; a++) args[a] = p;
  return FunctionType::get(i, args, false);
}

TileOpInfo tile_op(const Instruction& i) {
  StringRef n = callee_name(i);
  if (!n.consume_front("gw.vec.")) return {};
  if (n.consume_front("gid.")) return {TileOp::Gid, n[0] - 'x', 0};
  for (const OpName& o : kNames) {
    StringRef rest = n;
    if (!rest.consume_front(o.name)) continue;
    int index = 0;
    if (o.indexed ? rest.consume_front(".") && !rest.getAsInteger(10, index) : rest.empty()) return {o.op, 0, index};
  }
  return {};
}

Function* declare_tile_op(Module& m, TileOp op, int index, Type* type) {
  LLVMContext& c = m.getContext();
  Type *i1 = Type::getInt1Ty(c), *i32 = Type::getInt32Ty(c), *none = Type::getVoidTy(c), *ptr = PointerType::getUnqual(c);
  std::string name = "gw.vec.";
  if (op == TileOp::Gid) name += std::string("gid.") + char('x' + index);
  for (const OpName& o : kNames) {
    if (o.op == op) name += o.name.str() + (o.indexed ? "." + std::to_string(index) : "");
  }
  auto declare = [&](FunctionType* t) {
    auto* f = cast<Function>(m.getOrInsertFunction(name, t).getCallee());
    f->setDoesNotThrow();
    return f;
  };
  // A function of where the thread is.
  auto position = [&](Type* result) {
    Function* f = declare(FunctionType::get(result, false));
    f->setDoesNotAccessMemory();
    f->setWillReturn();
    f->addFnAttr(Attribute::Speculatable);
    return f;
  };
  // Depends on who takes part, or on when it is executed: must stay where it is.
  auto anchored = [&](FunctionType* t) {
    Function* f = declare(t);
    f->setConvergent();
    f->addFnAttr(Attribute::NoDuplicate);
    return f;
  };
  switch (op) {
    case TileOp::Gid: case TileOp::Thread: case TileOp::Lane: case TileOp::State: return position(i32);
    case TileOp::Private: return position(ptr);
    case TileOp::All: return anchored(FunctionType::get(i1, {i1}, false));
    case TileOp::Count: return anchored(FunctionType::get(i32, {i1}, false));
    case TileOp::Clip: return anchored(FunctionType::get(none, {i32}, true));
    case TileOp::Rows: return anchored(FunctionType::get(none, {Type::getInt64Ty(c)}, false));
    case TileOp::Contribute: return anchored(FunctionType::get(none, {i1}, false));
    case TileOp::Save: return anchored(FunctionType::get(none, {type}, false));
    case TileOp::Restore: return anchored(FunctionType::get(type, false));
    case TileOp::Total: return anchored(FunctionType::get(i32, false));
    case TileOp::Give: return anchored(FunctionType::get(none, {Type::getInt64Ty(c), i1}, false));
    case TileOp::Peer: return anchored(FunctionType::get(Type::getInt64Ty(c), {i32}, false));
    case TileOp::Members: case TileOp::Yes: return anchored(FunctionType::get(i32, false));
    case TileOp::Same: return anchored(FunctionType::get(i32, {Type::getInt64Ty(c)}, false));
    case TileOp::Strip: case TileOp::Park: case TileOp::Yield: return anchored(FunctionType::get(none, false));
    case TileOp::None: break;
  }
  return nullptr;
}

}  // namespace gw::vec
