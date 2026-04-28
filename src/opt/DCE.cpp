// DCE.cpp — Dead Code Elimination.
//
// Removes instructions that produce a value and have no uses, provided
// they have no side effects (stores, calls, terminators are kept).
//
// Approach: liveness via worklist. seed the worklist with every
// "trivially live" instruction (terminator, store, call) and propagate
// liveness backward across operands. Anything not marked live is erased.

#include "myotis/ir/Function.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"
#include "myotis/opt/PassManager.h"

#include <queue>
#include <unordered_set>

namespace myotis {

namespace {

class DCEPass final : public FunctionPass {
public:
  std::string name() const override { return "dce"; }
  bool run(IRFunction &f) override;
};

bool DCEPass::run(IRFunction &f) {
  std::unordered_set<Instruction *> live;
  std::queue<Instruction *> work;

  // Seed with side-effecting / terminator instructions.
  for (auto &bbu : f.blocks()) {
    for (auto &Iu : bbu->instructions()) {
      Instruction *I = Iu.get();
      if (opcodeHasSideEffects(I->opcode())) {
        if (live.insert(I).second) work.push(I);
      }
    }
  }

  // Propagate.
  while (!work.empty()) {
    Instruction *I = work.front(); work.pop();
    for (unsigned i = 0; i < I->numOperands(); ++i) {
      Value *op = I->operand(i);
      if (!op) continue;
      if (op->kind() != ValueKind::Instruction) continue;
      auto *In = static_cast<Instruction *>(op);
      if (live.insert(In).second) work.push(In);
    }
    // For phis, every incoming is already in the operand list; nothing extra.
  }

  // Erase dead instructions.
  bool changed = false;
  for (auto &bbu : f.blocks()) {
    auto &insts = bbu->instructions();
    for (auto it = insts.begin(); it != insts.end();) {
      Instruction *I = it->get();
      if (live.count(I) == 0) {
        auto next = std::next(it);
        bbu->eraseInstruction(I);
        it = next;
        changed = true;
      } else {
        ++it;
      }
    }
  }
  return changed;
}

}

std::unique_ptr<FunctionPass> createDCEPass() {
  return std::make_unique<DCEPass>();
}

} // namespace myotis
