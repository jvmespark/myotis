// LICM.cpp — Loop Invariant Code Motion.
//
// For each natural loop with a unique or synthesizable preheader,
// repeatedly move pure instructions whose operands are all defined outside
// the loop into the preheader.
//
// only hoist pure instructions: binary arithmetic, comparisons, unary,
// and casts. Anything with side effects (stores, calls, terminators) and
// memory loads (which may alias unknown memory) stays put.

#include "myotis/analysis/Dominance.h"
#include "myotis/analysis/LoopInfo.h"
#include "myotis/ir/Function.h"
#include "myotis/ir/IRBuilder.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"
#include "myotis/opt/PassManager.h"

namespace myotis {

namespace {

class LICMPass final : public FunctionPass {
public:
  std::string name() const override { return "licm"; }
  bool run(IRFunction &f) override;

private:
  bool isHoistable(Instruction *I) {
    Opcode op = I->opcode();
    if (opcodeIsBinaryArith(op)) return true;
    if (opcodeIsCompare(op))     return true;
    if (op == Opcode::Neg || op == Opcode::Not) return true;
    if (op == Opcode::ZExt || op == Opcode::SExt || op == Opcode::Trunc)
      return true;
    return false;
  }

  // Make sure `L` has a unique preheader: a single block that branches
  // unconditionally to the loop header and is not in the loop. If not,
  // create one by splitting the header's external predecessors.
  BasicBlock *getOrCreatePreheader(IRFunction &f, Loop &L);

  bool runLoop(IRFunction &f, Loop &L);
};

BasicBlock *LICMPass::getOrCreatePreheader(IRFunction &f, Loop &L) {
  std::vector<BasicBlock *> outsidePreds;
  for (BasicBlock *p : L.header->predecessors()) {
    if (!L.contains(p)) outsidePreds.push_back(p);
  }
  if (outsidePreds.size() == 1) {
    // It's already a preheader if its only successor is the header.
    BasicBlock *p = outsidePreds[0];
    auto succs = p->successors();
    if (succs.size() == 1 && succs[0] == L.header) return p;
  }
  // Build a new preheader.
  BasicBlock *pre = f.insertBlockBefore(L.header, "loop.preheader");
  // Update outside predecessors' terminators to point at `pre`.
  for (BasicBlock *p : outsidePreds) {
    Instruction *T = p->terminator();
    for (unsigned i = 0; i < T->numOperands(); ++i) {
      if (T->operand(i) == L.header) T->setOperand(i, pre);
    }
  }
  // Update phi-incoming-block info in the header.
  for (auto &Iu : L.header->instructions()) {
    if (Iu->opcode() != Opcode::Phi) break;
    auto *P = static_cast<PhiInst *>(Iu.get());
    for (unsigned i = 0; i < P->numIncoming(); ++i) {
      BasicBlock *src = P->incomingBlock(i);
      if (!L.contains(src)) P->setIncomingBlock(i, pre);
    }
  }
  // Emit terminator: unconditional branch to header.
  auto br = std::make_unique<Instruction>(Opcode::Br, Type::getVoidTy());
  br->addOperand(L.header);
  pre->append(std::move(br));
  return pre;
}

bool LICMPass::runLoop(IRFunction &f, Loop &L) {
  BasicBlock *preheader = getOrCreatePreheader(f, L);
  bool changed = false;
  bool again = true;
  while (again) {
    again = false;
    for (BasicBlock *B : L.blocks) {
      auto &insts = B->instructions();
      for (auto it = insts.begin(); it != insts.end();) {
        Instruction *I = it->get();
        if (!isHoistable(I)) { ++it; continue; }
        // All operands must come from outside the loop.
        bool invariant = true;
        for (unsigned i = 0; i < I->numOperands(); ++i) {
          Value *op = I->operand(i);
          if (op->kind() == ValueKind::Instruction) {
            auto *In = static_cast<Instruction *>(op);
            if (L.contains(In->parent())) { invariant = false; break; }
          }
        }
        if (!invariant) { ++it; continue; }

        // Move I to the preheader, just before its terminator.
        auto owned = B->removeInstruction(I);
        auto preIt = preheader->instructions().end();
        if (preheader->terminator()) preIt = std::prev(preIt);
        preheader->insertBefore(preIt, std::move(owned));
        it = insts.begin();
        changed = true;
        again = true;
        break;
      }
      if (again) break;
    }
  }
  return changed;
}

bool LICMPass::run(IRFunction &f) {
  if (!f.entry()) return false;
  DominatorTree dt; dt.compute(f);
  LoopInfo li; li.compute(f, dt);
  bool changed = false;
  for (auto &L : const_cast<std::vector<Loop> &>(li.loops()))
    changed |= runLoop(f, L);
  return changed;
}

}

std::unique_ptr<FunctionPass> createLICMPass() {
  return std::make_unique<LICMPass>();
}

} // namespace myotis
