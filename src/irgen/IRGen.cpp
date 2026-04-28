#include "myotis/irgen/IRGen.h"

#include "myotis/ir/IRBuilder.h"
#include "myotis/ir/Module.h"

#include <stack>
#include <unordered_map>

namespace myotis {

namespace {

const Type *toIRType(AstTypeKind k) {
  switch (k) {
  case AstTypeKind::Void: return Type::getVoidTy();
  case AstTypeKind::I1:   return Type::getInt1Ty();
  case AstTypeKind::I8:   return Type::getInt8Ty();
  case AstTypeKind::I16:  return Type::getInt16Ty();
  case AstTypeKind::I32:  return Type::getInt32Ty();
  case AstTypeKind::I64:  return Type::getInt64Ty();
  }
  return Type::getInt32Ty();
}

class FunctionLowerer {
public:
  FunctionLowerer(IRModule &mod, IRFunction *f, const Function &astFn,
                  DiagnosticEngine &diags)
      : mod_(mod), f_(f), astFn_(astFn), diags_(diags), builder_(mod) {}

  void run() {
    BasicBlock *entry = f_->appendBlock("entry");
    builder_.setInsertPoint(entry);

    // Materialize parameter slots so writes to params behave like locals.
    for (unsigned i = 0; i < astFn_.params.size(); ++i) {
      const Param &p = astFn_.params[i];
      const Type *t = toIRType(p.type.kind);
      AllocaInst *slot = builder_.createAlloca(t, p.name + ".addr");
      builder_.createStore(f_->arg(i), slot);
      locals_[p.name] = {slot, t};
    }

    lowerStmt(*astFn_.body);

    // Ensure terminator on the final block.
    BasicBlock *cur = builder_.insertBlock();
    if (cur && !cur->terminator()) {
      if (f_->returnType()->isVoid())
        builder_.createReturn(nullptr);
      else
        builder_.createReturn(mod_.getConstantInt(f_->returnType(), 0));
    }
  }

private:
  struct Slot {
    AllocaInst *addr;
    const Type *ty;
  };

  IRModule &mod_;
  IRFunction *f_;
  const Function &astFn_;
  DiagnosticEngine &diags_;
  IRBuilder builder_;

  // Stack of variable scopes (innermost last).
  std::unordered_map<std::string, Slot> locals_;

  // Loop targets for `break` / `continue`.
  struct LoopCtx {
    BasicBlock *header;
    BasicBlock *exit;
  };
  std::vector<LoopCtx> loopStack_;

  // -----------------------------------------------------------------------
  // Statement lowering
  // -----------------------------------------------------------------------
  void lowerStmt(const Stmt &s) {
    switch (s.kind) {
    case StmtKind::Block: {
      auto saved = locals_;
      for (auto &c : s.stmts) {
        lowerStmt(*c);
        // Stop emitting if the previous statement terminated control flow
        // (e.g. a return), which leaves no current block.
        if (!builder_.insertBlock() ||
            builder_.insertBlock()->terminator())
          break;
      }
      locals_ = saved;
      return;
    }
    case StmtKind::Let: {
      const Type *ty = toIRType(s.declType.kind);
      AllocaInst *slot = builder_.createAlloca(ty, s.name + ".addr");
      if (s.init) {
        Value *init = lowerExpr(*s.init, ty);
        builder_.createStore(init, slot);
      }
      locals_[s.name] = {slot, ty};
      return;
    }
    case StmtKind::ExprStmt:
      lowerExpr(*s.expr, nullptr);
      return;
    case StmtKind::Return: {
      if (s.expr) {
        Value *v = lowerExpr(*s.expr, f_->returnType());
        builder_.createReturn(v);
      } else {
        builder_.createReturn(nullptr);
      }
      // Move to a fresh, unreachable block so subsequent code in the same
      // AST block is still well-formed but dead.
      BasicBlock *dead = f_->appendBlock("after.ret");
      builder_.setInsertPoint(dead);
      return;
    }
    case StmtKind::If: {
      Value *cond = lowerCond(*s.expr);
      BasicBlock *thenBB = f_->appendBlock("if.then");
      BasicBlock *elseBB = s.elseBranch ? f_->appendBlock("if.else") : nullptr;
      BasicBlock *contBB = f_->appendBlock("if.cont");

      builder_.createCondBr(cond, thenBB, elseBB ? elseBB : contBB);

      builder_.setInsertPoint(thenBB);
      lowerStmt(*s.thenBranch);
      if (!builder_.insertBlock()->terminator())
        builder_.createBr(contBB);

      if (elseBB) {
        builder_.setInsertPoint(elseBB);
        lowerStmt(*s.elseBranch);
        if (!builder_.insertBlock()->terminator())
          builder_.createBr(contBB);
      }
      builder_.setInsertPoint(contBB);
      return;
    }
    case StmtKind::While: {
      BasicBlock *header = f_->appendBlock("while.header");
      BasicBlock *body   = f_->appendBlock("while.body");
      BasicBlock *exit   = f_->appendBlock("while.exit");
      builder_.createBr(header);

      builder_.setInsertPoint(header);
      Value *cond = lowerCond(*s.expr);
      builder_.createCondBr(cond, body, exit);

      builder_.setInsertPoint(body);
      loopStack_.push_back({header, exit});
      lowerStmt(*s.body);
      loopStack_.pop_back();
      if (!builder_.insertBlock()->terminator())
        builder_.createBr(header);

      builder_.setInsertPoint(exit);
      return;
    }
    case StmtKind::Break:
      if (loopStack_.empty()) {
        diags_.error(s.loc, "'break' outside of loop");
        return;
      }
      builder_.createBr(loopStack_.back().exit);
      builder_.setInsertPoint(f_->appendBlock("after.break"));
      return;
    case StmtKind::Continue:
      if (loopStack_.empty()) {
        diags_.error(s.loc, "'continue' outside of loop");
        return;
      }
      builder_.createBr(loopStack_.back().header);
      builder_.setInsertPoint(f_->appendBlock("after.continue"));
      return;
    }
  }

  // Lower an expression used as a boolean condition. Anything non-i1 is
  // implicitly compared against zero.
  Value *lowerCond(const Expr &e) {
    Value *v = lowerExpr(e, nullptr);
    if (v->type()->isInt(1)) return v;
    Value *zero = mod_.getConstantInt(v->type(), 0);
    return builder_.createICmp(Opcode::ICmpNe, v, zero, "tobool");
  }

  // -----------------------------------------------------------------------
  // Expression lowering
  //
  // `targetTy` is an optional integer type to coerce the result into; if
  // null, the expression's natural type is used.
  // -----------------------------------------------------------------------
  Value *lowerExpr(const Expr &e, const Type *targetTy) {
    Value *v = lowerExprRaw(e);
    if (targetTy && v->type() != targetTy && v->type()->isInt() &&
        targetTy->isInt())
      v = coerce(v, targetTy);
    return v;
  }

  Value *coerce(Value *v, const Type *ty) {
    unsigned from = v->type()->bitWidth();
    unsigned to   = ty->bitWidth();
    if (from == to) return v;
    if (from < to)  return builder_.createSExt(v, ty, "sext");
    return builder_.createTrunc(v, ty, "trunc");
  }

  Value *lowerExprRaw(const Expr &e) {
    switch (e.kind) {
    case ExprKind::IntLit:
      return mod_.getConstantInt(Type::getInt32Ty(), e.intValue);
    case ExprKind::BoolLit:
      return mod_.getConstantInt(Type::getInt1Ty(), e.intValue);
    case ExprKind::VarRef: {
      auto it = locals_.find(e.name);
      if (it == locals_.end()) {
        diags_.error(e.loc, "unknown variable '" + e.name + "'");
        return mod_.getConstantInt(Type::getInt32Ty(), 0);
      }
      return builder_.createLoad(it->second.ty, it->second.addr, e.name);
    }
    case ExprKind::Assign: {
      auto it = locals_.find(e.name);
      if (it == locals_.end()) {
        diags_.error(e.loc, "unknown variable '" + e.name + "'");
        return mod_.getConstantInt(Type::getInt32Ty(), 0);
      }
      Value *rhs = lowerExpr(*e.lhs, it->second.ty);
      builder_.createStore(rhs, it->second.addr);
      return rhs;
    }
    case ExprKind::Unary: {
      Value *v = lowerExpr(*e.lhs, nullptr);
      switch (e.unOp) {
      case UnOp::Neg:    return builder_.createNeg(v, "neg");
      case UnOp::Not:    return builder_.createNot(v, "not");
      case UnOp::LogNot: {
        Value *zero = mod_.getConstantInt(v->type(), 0);
        return builder_.createICmp(Opcode::ICmpEq, v, zero, "lnot");
      }
      }
      return v;
    }
    case ExprKind::Binary:
      return lowerBinary(e);
    case ExprKind::Call: {
      IRFunction *callee = mod_.getFunction(e.name);
      if (!callee) {
        diags_.error(e.loc, "unknown function '" + e.name + "'");
        return mod_.getConstantInt(Type::getInt32Ty(), 0);
      }
      std::vector<Value *> args;
      args.reserve(e.args.size());
      for (unsigned i = 0; i < e.args.size(); ++i) {
        const Type *pt = i < callee->numParams() ? callee->arg(i)->type()
                                                 : nullptr;
        args.push_back(lowerExpr(*e.args[i], pt));
      }
      return builder_.createCall(callee, args, "call");
    }
    }
    return mod_.getConstantInt(Type::getInt32Ty(), 0);
  }

  Value *lowerBinary(const Expr &e) {
    // Logical && / || implemented as short-circuiting CFG.
    if (e.binOp == BinOp::LogAnd || e.binOp == BinOp::LogOr) {
      Value *lhs = lowerCond(*e.lhs);
      BasicBlock *rhsBB = f_->appendBlock("logic.rhs");
      BasicBlock *endBB = f_->appendBlock("logic.end");
      BasicBlock *fromBB = builder_.insertBlock();

      if (e.binOp == BinOp::LogAnd)
        builder_.createCondBr(lhs, rhsBB, endBB);
      else
        builder_.createCondBr(lhs, endBB, rhsBB);

      builder_.setInsertPoint(rhsBB);
      Value *rhs = lowerCond(*e.rhs);
      BasicBlock *rhsExit = builder_.insertBlock();
      builder_.createBr(endBB);

      builder_.setInsertPoint(endBB);
      PhiInst *phi = builder_.createPhi(Type::getInt1Ty(), "logic");
      Value *shortVal = mod_.getConstantInt(Type::getInt1Ty(),
                                            e.binOp == BinOp::LogOr ? 1 : 0);
      phi->addIncoming(shortVal, fromBB);
      phi->addIncoming(rhs, rhsExit);
      return phi;
    }

    Value *l = lowerExpr(*e.lhs, nullptr);
    Value *r = lowerExpr(*e.rhs, nullptr);

    // Promote operands to a common width.
    if (l->type() != r->type() && l->type()->isInt() && r->type()->isInt()) {
      const Type *t = l->type()->bitWidth() >= r->type()->bitWidth()
                          ? l->type()
                          : r->type();
      l = coerce(l, t);
      r = coerce(r, t);
    }

    Opcode op;
    switch (e.binOp) {
    case BinOp::Add:    op = Opcode::Add;     break;
    case BinOp::Sub:    op = Opcode::Sub;     break;
    case BinOp::Mul:    op = Opcode::Mul;     break;
    case BinOp::SDiv:   op = Opcode::SDiv;    break;
    case BinOp::SRem:   op = Opcode::SRem;    break;
    case BinOp::And:    op = Opcode::And;     break;
    case BinOp::Or:     op = Opcode::Or;      break;
    case BinOp::Xor:    op = Opcode::Xor;     break;
    case BinOp::Shl:    op = Opcode::Shl;     break;
    case BinOp::AShr:   op = Opcode::AShr;    break;
    case BinOp::Eq:     op = Opcode::ICmpEq;  break;
    case BinOp::Ne:     op = Opcode::ICmpNe;  break;
    case BinOp::Lt:     op = Opcode::ICmpSlt; break;
    case BinOp::Le:     op = Opcode::ICmpSle; break;
    case BinOp::Gt:     op = Opcode::ICmpSgt; break;
    case BinOp::Ge:     op = Opcode::ICmpSge; break;
    default: op = Opcode::Add; break;
    }
    if (opcodeIsCompare(op))
      return builder_.createICmp(op, l, r, "cmp");
    return builder_.createBinOp(op, l, r, opcodeName(op));
  }
};

} // namespace

std::unique_ptr<IRModule> IRGenerator::run(const Module &astMod) {
  auto mod = std::make_unique<IRModule>(astMod.name);

  // First pass: declare all functions so calls can resolve in any order.
  for (auto &fn : astMod.functions) {
    std::vector<const Type *> pts;
    std::vector<std::string> pns;
    pts.reserve(fn->params.size());
    pns.reserve(fn->params.size());
    for (auto &p : fn->params) {
      pts.push_back(toIRType(p.type.kind));
      pns.push_back(p.name);
    }
    mod->createFunction(fn->name, toIRType(fn->returnType.kind), pts, pns,
                        fn->isExtern);
  }

  // Second pass: lower bodies.
  for (auto &fn : astMod.functions) {
    if (fn->isExtern) continue;
    IRFunction *irFn = mod->getFunction(fn->name);
    FunctionLowerer L(*mod, irFn, *fn, diags_);
    L.run();
  }

  return mod;
}

} // namespace myotis
