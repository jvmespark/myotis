// ConstFold.cpp — fold integer constants and apply algebraic identities.
//
// Iteratively scans every block applying:
//   - Pure integer arithmetic on two ConstantInt operands -> ConstantInt
//   - x + 0, x - 0, x * 1, x * 0, x & 0, x | -1, x ^ 0, x << 0, x >> 0
//   - Trivial compares (k cmp k')
//   - Trunc/SExt/ZExt of a ConstantInt
//   - If the condition of CondBr is a constant, replace with a Br.
//
// Stops when a pass over the function makes no change.

#include "myotis/ir/Function.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"
#include "myotis/opt/PassManager.h"

#include <cstdint>

namespace myotis {

namespace {

class ConstFoldPass final : public FunctionPass {
public:
  std::string name() const override { return "constfold"; }
  bool run(IRFunction &f) override;

private:
  IRModule *mod_ = nullptr;
  bool foldInst(Instruction *I);
  ConstantInt *asConst(Value *v) {
    return v->kind() == ValueKind::ConstantInt
               ? static_cast<ConstantInt *>(v)
               : nullptr;
  }
  ConstantInt *makeConst(const Type *ty, std::int64_t v) {
    return mod_->getConstantInt(ty, v);
  }
  // Truncate v to the bit width of ty (signed-aware).
  static std::int64_t maskTo(std::int64_t v, unsigned bits) {
    if (bits >= 64) return v;
    std::int64_t mask = (std::int64_t(1) << bits) - 1;
    std::int64_t x = v & mask;
    // sign-extend
    std::int64_t signBit = std::int64_t(1) << (bits - 1);
    if (x & signBit) x |= ~mask;
    return x;
  }
};

bool ConstFoldPass::foldInst(Instruction *I) {
  Opcode op = I->opcode();

  // CondBr with constant cond -> Br
  if (op == Opcode::CondBr) {
    if (auto *c = asConst(I->operand(0))) {
      BasicBlock *t = static_cast<BasicBlock *>(I->operand(1));
      BasicBlock *e = static_cast<BasicBlock *>(I->operand(2));
      BasicBlock *kept = c->value() ? t : e;
      BasicBlock *removed = c->value() ? e : t;
      // Detach phis in `removed` from this block.
      for (auto &Iu : removed->instructions()) {
        if (Iu->opcode() == Opcode::Phi)
          static_cast<PhiInst *>(Iu.get())->removeIncomingFrom(I->parent());
      }
      // Replace this CondBr with an unconditional Br.
      I->dropAllReferences();
      I->setOpcode(Opcode::Br);
      I->addOperand(kept);
      return true;
    }
  }

  // Casts of constants
  if (op == Opcode::ZExt || op == Opcode::SExt || op == Opcode::Trunc) {
    if (auto *c = asConst(I->operand(0))) {
      std::int64_t v = c->value();
      unsigned dest = I->type()->bitWidth();
      std::int64_t r = (op == Opcode::ZExt)
                           ? (dest >= 64 ? v
                                         : v & ((std::int64_t(1) << dest) - 1))
                           : (op == Opcode::SExt) ? maskTo(v, dest)
                                                  : maskTo(v, dest);
      ConstantInt *folded = makeConst(I->type(), r);
      I->replaceAllUsesWith(folded);
      return true;
    }
  }

  // Comparisons of two constants
  if (opcodeIsCompare(op)) {
    auto *l = asConst(I->operand(0));
    auto *r = asConst(I->operand(1));
    if (l && r) {
      bool b;
      switch (op) {
      case Opcode::ICmpEq:  b = l->value() == r->value(); break;
      case Opcode::ICmpNe:  b = l->value() != r->value(); break;
      case Opcode::ICmpSlt: b = l->value() <  r->value(); break;
      case Opcode::ICmpSle: b = l->value() <= r->value(); break;
      case Opcode::ICmpSgt: b = l->value() >  r->value(); break;
      case Opcode::ICmpSge: b = l->value() >= r->value(); break;
      default: return false;
      }
      I->replaceAllUsesWith(makeConst(Type::getInt1Ty(), b ? 1 : 0));
      return true;
    }
  }

  // Binary arithmetic/bitwise
  if (opcodeIsBinaryArith(op)) {
    Value *L = I->operand(0);
    Value *R = I->operand(1);
    auto *lc = asConst(L);
    auto *rc = asConst(R);
    unsigned bits = I->type()->bitWidth();

    if (lc && rc) {
      std::int64_t a = lc->value();
      std::int64_t b = rc->value();
      std::int64_t r = 0;
      bool ok = true;
      switch (op) {
      case Opcode::Add:  r = a + b; break;
      case Opcode::Sub:  r = a - b; break;
      case Opcode::Mul:  r = a * b; break;
      case Opcode::SDiv: if (b == 0) { ok = false; break; } r = a / b; break;
      case Opcode::SRem: if (b == 0) { ok = false; break; } r = a % b; break;
      case Opcode::And:  r = a & b; break;
      case Opcode::Or:   r = a | b; break;
      case Opcode::Xor:  r = a ^ b; break;
      case Opcode::Shl:  r = a << (b & 63); break;
      case Opcode::AShr: r = a >> (b & 63); break;
      default: ok = false; break;
      }
      if (ok) {
        I->replaceAllUsesWith(makeConst(I->type(), maskTo(r, bits)));
        return true;
      }
    }

    // Algebraic identities
    auto isZero = [&](Value *v) {
      auto *c = asConst(v); return c && c->value() == 0;
    };
    auto isOne = [&](Value *v) {
      auto *c = asConst(v); return c && c->value() == 1;
    };
    auto isAllOnes = [&](Value *v) {
      auto *c = asConst(v); return c && maskTo(c->value(), bits) == -1;
    };

    switch (op) {
    case Opcode::Add:
      if (isZero(R)) { I->replaceAllUsesWith(L); return true; }
      if (isZero(L)) { I->replaceAllUsesWith(R); return true; }
      break;
    case Opcode::Sub:
      if (isZero(R)) { I->replaceAllUsesWith(L); return true; }
      if (L == R)    { I->replaceAllUsesWith(makeConst(I->type(), 0)); return true; }
      break;
    case Opcode::Mul:
      if (isOne(R)) { I->replaceAllUsesWith(L); return true; }
      if (isOne(L)) { I->replaceAllUsesWith(R); return true; }
      if (isZero(R) || isZero(L)) {
        I->replaceAllUsesWith(makeConst(I->type(), 0));
        return true;
      }
      break;
    case Opcode::And:
      if (isZero(R) || isZero(L)) {
        I->replaceAllUsesWith(makeConst(I->type(), 0));
        return true;
      }
      if (isAllOnes(R)) { I->replaceAllUsesWith(L); return true; }
      if (isAllOnes(L)) { I->replaceAllUsesWith(R); return true; }
      if (L == R) { I->replaceAllUsesWith(L); return true; }
      break;
    case Opcode::Or:
      if (isZero(R)) { I->replaceAllUsesWith(L); return true; }
      if (isZero(L)) { I->replaceAllUsesWith(R); return true; }
      if (isAllOnes(R) || isAllOnes(L)) {
        I->replaceAllUsesWith(makeConst(I->type(), -1));
        return true;
      }
      if (L == R) { I->replaceAllUsesWith(L); return true; }
      break;
    case Opcode::Xor:
      if (isZero(R)) { I->replaceAllUsesWith(L); return true; }
      if (isZero(L)) { I->replaceAllUsesWith(R); return true; }
      if (L == R) { I->replaceAllUsesWith(makeConst(I->type(), 0)); return true; }
      break;
    case Opcode::Shl:
    case Opcode::AShr:
      if (isZero(R)) { I->replaceAllUsesWith(L); return true; }
      break;
    case Opcode::SDiv:
      if (isOne(R)) { I->replaceAllUsesWith(L); return true; }
      break;
    default: break;
    }
  }

  // Unary
  if (op == Opcode::Neg) {
    if (auto *c = asConst(I->operand(0))) {
      I->replaceAllUsesWith(
          makeConst(I->type(), maskTo(-c->value(), I->type()->bitWidth())));
      return true;
    }
  }
  if (op == Opcode::Not) {
    if (auto *c = asConst(I->operand(0))) {
      I->replaceAllUsesWith(
          makeConst(I->type(), maskTo(~c->value(), I->type()->bitWidth())));
      return true;
    }
  }

  // Phi where all incoming are identical -> replace with that value.
  if (op == Opcode::Phi) {
    auto *P = static_cast<PhiInst *>(I);
    if (P->numIncoming() == 0) return false;
    Value *v = P->incomingValue(0);
    bool allSame = true;
    for (unsigned i = 1; i < P->numIncoming(); ++i) {
      if (P->incomingValue(i) != v) { allSame = false; break; }
    }
    if (allSame && v != I) {
      I->replaceAllUsesWith(v);
      return true;
    }
  }

  return false;
}

bool ConstFoldPass::run(IRFunction &f) {
  if (!f.entry()) return false;
  mod_ = f.module();
  bool anyChange = false;
  bool changed = true;
  while (changed) {
    changed = false;
    for (auto &bbu : f.blocks()) {
      auto &insts = bbu->instructions();
      for (auto it = insts.begin(); it != insts.end();) {
        Instruction *I = it->get();
        bool produced = !I->type()->isVoid();
        bool folded = foldInst(I);
        if (folded && produced && !I->hasUses() && !opcodeHasSideEffects(I->opcode())) {
          // Replaced and now dead.
          auto next = std::next(it);
          bbu->eraseInstruction(I);
          it = next;
        } else {
          ++it;
        }
        if (folded) { changed = true; anyChange = true; }
      }
    }
  }
  return anyChange;
}

}

std::unique_ptr<FunctionPass> createConstFoldPass() {
  return std::make_unique<ConstFoldPass>();
}

} // namespace myotis
