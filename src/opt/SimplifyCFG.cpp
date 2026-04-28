// SimplifyCFG.cpp — light CFG cleanup.
//
// Currently performs:
//   - Remove unreachable blocks.
//   - Merge a block into its sole successor when:
//       - the block ends with an unconditional Br
//       - the successor has exactly one predecessor (this block)
//       - the successor has no phi nodes (or its phis become trivial)
//   - Eliminate trivially-redundant CondBr (both targets identical).
//
// Repeats to a fixpoint.

#include "myotis/ir/Function.h"
#include "myotis/ir/Value.h"
#include "myotis/opt/PassManager.h"

#include <queue>
#include <unordered_set>

namespace myotis {

namespace {

class SimplifyCFGPass final : public FunctionPass {
public:
  std::string name() const override { return "simplifycfg"; }
  bool run(IRFunction &f) override;

private:
  bool removeUnreachable(IRFunction &f);
  bool foldRedundantCondBr(IRFunction &f);
  bool mergeStraightLine(IRFunction &f);
};

bool SimplifyCFGPass::removeUnreachable(IRFunction &f) {
  if (!f.entry()) return false;
  std::unordered_set<BasicBlock *> reachable;
  std::queue<BasicBlock *> q;
  q.push(f.entry()); reachable.insert(f.entry());
  while (!q.empty()) {
    BasicBlock *B = q.front(); q.pop();
    for (BasicBlock *S : B->successors()) {
      if (reachable.insert(S).second) q.push(S);
    }
  }

  std::vector<BasicBlock *> toErase;
  for (auto &bbu : f.blocks()) {
    if (!reachable.count(bbu.get())) toErase.push_back(bbu.get());
  }
  if (toErase.empty()) return false;

  // Before erasing, fix phis in surviving blocks that referenced these.
  for (auto &bbu : f.blocks()) {
    if (!reachable.count(bbu.get())) continue;
    auto &insts = bbu->instructions();
    for (auto &Iu : insts) {
      if (Iu->opcode() != Opcode::Phi) continue;
      auto *P = static_cast<PhiInst *>(Iu.get());
      for (BasicBlock *D : toErase) P->removeIncomingFrom(D);
    }
  }
  for (BasicBlock *D : toErase) f.eraseBlock(D);
  return true;
}

bool SimplifyCFGPass::foldRedundantCondBr(IRFunction &f) {
  bool changed = false;
  for (auto &bbu : f.blocks()) {
    Instruction *T = bbu->terminator();
    if (!T || T->opcode() != Opcode::CondBr) continue;
    BasicBlock *t = static_cast<BasicBlock *>(T->operand(1));
    BasicBlock *e = static_cast<BasicBlock *>(T->operand(2));
    if (t == e) {
      T->dropAllReferences();
      T->setOpcode(Opcode::Br);
      T->addOperand(t);
      changed = true;
    }
  }
  return changed;
}

bool SimplifyCFGPass::mergeStraightLine(IRFunction &f) {
  bool changed = false;
  bool again = true;
  while (again) {
    again = false;
    for (auto it = f.blocks().begin(); it != f.blocks().end();) {
      BasicBlock *bb = it->get();
      Instruction *T = bb->terminator();
      if (!T || T->opcode() != Opcode::Br) { ++it; continue; }
      BasicBlock *succ = static_cast<BasicBlock *>(T->operand(0));
      if (succ == bb || succ == f.entry()) { ++it; continue; }
      auto preds = succ->predecessors();
      if (preds.size() != 1 || preds[0] != bb) { ++it; continue; }

      // Successor must not start with phis
      bool fixablePhis = true;
      for (auto &Iu : succ->instructions()) {
        if (Iu->opcode() != Opcode::Phi) break;
      }
      // Replace any single-incoming phis with their incoming value.
      for (auto pit = succ->instructions().begin();
           pit != succ->instructions().end();) {
        if ((*pit)->opcode() != Opcode::Phi) break;
        auto *P = static_cast<PhiInst *>(pit->get());
        if (P->numIncoming() == 1) {
          P->replaceAllUsesWith(P->incomingValue(0));
          auto next = std::next(pit);
          succ->eraseInstruction(P);
          pit = next;
        } else {
          fixablePhis = false;
          break;
        }
      }
      if (!fixablePhis) { ++it; continue; }

      // Erase the Br terminator; splice succ's instructions onto bb.
      bb->eraseInstruction(T);
      while (!succ->instructions().empty()) {
        auto owned = succ->removeInstruction(succ->instructions().front().get());
        bb->append(std::move(owned));
      }
      f.eraseBlock(succ);
      changed = true;
      again = true;
      it = f.blocks().begin();
    }
  }
  return changed;
}

bool SimplifyCFGPass::run(IRFunction &f) {
  bool anyChange = false;
  bool changed = true;
  while (changed) {
    changed = false;
    changed |= foldRedundantCondBr(f);
    changed |= removeUnreachable(f);
    changed |= mergeStraightLine(f);
    anyChange |= changed;
  }
  return anyChange;
}

}

std::unique_ptr<FunctionPass> createSimplifyCFGPass() {
  return std::make_unique<SimplifyCFGPass>();
}

} // namespace myotis
