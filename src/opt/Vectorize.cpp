// Vectorize.cpp — basic-block straight-line SLP-style vectorization.
//
// scan each basic block looking for groups of N consecutive identical
// scalar arithmetic ops (Add/Sub/Mul/And/Or/Xor) where N is one of {4, 8,
// 16} and the operands are independent (no group member is an operand of
// another). When a group is found:
//
//   - Build a `vec.build` instruction that packs the N left-hand scalars
//     into a <N x iW> vector, and another for the right-hand sides.
//   - Emit a single `vec.add` (or analogous) on the two vector inputs.
//   - Replace each scalar use of the original ops with a `vec.extract`.
//   - Erase the original scalar ops.
//
// todo: alias analysis and more elaborate cost modeling
//
#include "myotis/ir/Function.h"
#include "myotis/ir/IRBuilder.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"
#include "myotis/opt/PassManager.h"

#include <unordered_set>

namespace myotis {

namespace {

class VectorizePass final : public FunctionPass {
public:
  std::string name() const override { return "vectorize"; }
  bool run(IRFunction &f) override;

private:
  bool isVectorizableScalar(Instruction *I) {
    switch (I->opcode()) {
    case Opcode::Add: case Opcode::Sub: case Opcode::Mul:
    case Opcode::And: case Opcode::Or:  case Opcode::Xor:
      return I->type()->isInt() &&
             (I->type()->bitWidth() == 32 ||
              I->type()->bitWidth() == 16 ||
              I->type()->bitWidth() == 64);
    default: return false;
    }
  }

  Opcode toVecOpcode(Opcode s) {
    switch (s) {
    case Opcode::Add: return Opcode::VecAdd;
    case Opcode::Sub: return Opcode::VecSub;
    case Opcode::Mul: return Opcode::VecMul;
    case Opcode::And: return Opcode::VecAnd;
    case Opcode::Or:  return Opcode::VecOr;
    case Opcode::Xor: return Opcode::VecXor;
    default: return s;
    }
  }

  // Try to vectorize a run [first, last) of scalar ops in `bb`. Returns
  // true if it did something.
  bool tryVectorizeRun(IRFunction &f, BasicBlock *bb,
                       std::vector<Instruction *> &group);
};

bool VectorizePass::tryVectorizeRun(IRFunction &f, BasicBlock *bb,
                                    std::vector<Instruction *> &group) {
  if (group.size() < 4) return false;
  // Pick the largest power of two from {16, 8, 4} that fits.
  unsigned lanes = group.size() >= 16 ? 16 : (group.size() >= 8 ? 8 : 4);
  group.resize(lanes);

  // Validate independence: no member of `group` may be an operand of any other member.
  std::unordered_set<Instruction *> set(group.begin(), group.end());
  for (Instruction *I : group) {
    for (unsigned k = 0; k < I->numOperands(); ++k) {
      Value *o = I->operand(k);
      if (o->kind() == ValueKind::Instruction &&
          set.count(static_cast<Instruction *>(o)))
        return false;
    }
  }

  IRModule *mod = f.module();
  Opcode sOp = group[0]->opcode();
  Opcode vOp = toVecOpcode(sOp);
  unsigned bits = group[0]->type()->bitWidth();
  const Type *vecTy = Type::getVectorTy(bits, lanes);

  // Insert before the first member of the group.
  Instruction *firstMember = group[0];
  auto &insts = bb->instructions();
  auto it = insts.begin();
  while (it != insts.end() && it->get() != firstMember) ++it;

  // Build LHS vector.
  auto buildL = std::make_unique<Instruction>(Opcode::VecBuild, vecTy,
                                              "vec.lhs");
  for (Instruction *m : group) buildL->addOperand(m->operand(0));
  Instruction *bL = buildL.get();
  bb->insertBefore(it, std::move(buildL));

  auto buildR = std::make_unique<Instruction>(Opcode::VecBuild, vecTy,
                                              "vec.rhs");
  for (Instruction *m : group) buildR->addOperand(m->operand(1));
  Instruction *bR = buildR.get();
  bb->insertBefore(it, std::move(buildR));

  auto vec = std::make_unique<Instruction>(vOp, vecTy, "vec");
  vec->addOperand(bL);
  vec->addOperand(bR);
  Instruction *vecRaw = vec.get();
  bb->insertBefore(it, std::move(vec));

  // Replace each scalar with a vec.extract.
  for (unsigned i = 0; i < lanes; ++i) {
    auto ext = std::make_unique<Instruction>(Opcode::VecExtract,
                                             group[i]->type(), "lane");
    ext->addOperand(vecRaw);
    ext->addOperand(mod->getConstantInt(Type::getInt32Ty(), i));
    Instruction *eRaw = ext.get();
    bb->insertBefore(it, std::move(ext));
    group[i]->replaceAllUsesWith(eRaw);
  }
  // Erase original scalars.
  for (Instruction *m : group) bb->eraseInstruction(m);

  return true;
}

bool VectorizePass::run(IRFunction &f) {
  bool changed = false;
  for (auto &bbu : f.blocks()) {
    BasicBlock *bb = bbu.get();
    bool again = true;
    while (again) {
      again = false;
      // Walk the block looking for runs of identical vectorizable scalars.
      std::vector<Instruction *> run;
      auto flush = [&]() {
        if (run.size() >= 4) {
          if (tryVectorizeRun(f, bb, run)) {
            changed = true;
            again = true;
          }
        }
        run.clear();
      };
      for (auto &Iu : bb->instructions()) {
        Instruction *I = Iu.get();
        if (!isVectorizableScalar(I)) { flush(); continue; }
        if (run.empty() || (run.front()->opcode() == I->opcode() &&
                            run.front()->type() == I->type())) {
          run.push_back(I);
        } else {
          flush();
          run.push_back(I);
        }
      }
      flush();
      if (again) break;
    }
  }
  return changed;
}

}

std::unique_ptr<FunctionPass> createVectorizePass() {
  return std::make_unique<VectorizePass>();
}

} // namespace myotis
