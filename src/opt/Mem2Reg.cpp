// Mem2Reg.cpp — promote allocas to SSA registers.
//
// SSA construction algorithm:
//
//   1. Identify "promotable" allocas: ones whose only uses are direct
//      load/store with a matching scalar type (no address-taken uses).
//   2. For each such alloca A, compute the set of blocks that store into A.
//      Place phi nodes at the iterated dominance frontier of those blocks.
//   3. Walk the dominator tree, maintaining a per-alloca renaming stack:
//        - On store, push the stored value.
//        - On load, replace with the top of stack and erase the load.
//        - On entering a successor block, append the current top of stack
//          as the incoming value for any phi for A in that successor.
//        - On exit, pop values pushed in this block.
//   4. Erase the now-dead allocas, stores, and loads.

#include "myotis/analysis/Dominance.h"
#include "myotis/ir/Function.h"
#include "myotis/ir/IRBuilder.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"
#include "myotis/opt/PassManager.h"

#include <algorithm>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace myotis {

namespace {

class Mem2RegPass final : public FunctionPass {
public:
  std::string name() const override { return "mem2reg"; }
  bool run(IRFunction &f) override;

private:
  // Per-alloca metadata.
  struct Info {
    AllocaInst *alloc;
    const Type *ty;
    std::vector<BasicBlock *> definingBlocks; // blocks containing a store
    std::unordered_map<BasicBlock *, PhiInst *> phis;
    unsigned id; // index used in the rename stacks
  };

  bool isPromotable(AllocaInst *A);
  void collect(IRFunction &f, std::vector<Info> &out);
  void insertPhis(IRFunction &f, std::vector<Info> &infos,
                  const DominatorTree &dt, const DominanceFrontier &df);
  void rename(IRFunction &f, std::vector<Info> &infos,
              const DominatorTree &dt);
  void renameBlock(BasicBlock *bb, std::vector<Info> &infos,
                   std::vector<std::vector<Value *>> &stacks,
                   const DominatorTree &dt,
                   std::unordered_set<BasicBlock *> &visited);
};

bool Mem2RegPass::isPromotable(AllocaInst *A) {
  // The alloca's "value" is a pointer; uses must be Loads or Stores
  // (as the address operand) of the same scalar type, with no other
  // uses. This is the same condition LLVM's PromoteMemToReg uses.
  for (Use *u = A->useList(); u; u = u->next_) {
    Instruction *user = u->user();
    if (!user) return false;
    if (user->opcode() == Opcode::Load) {
      if (user->type() != A->allocatedType()) return false;
      // Loads use the alloca only as the address operand (operand 0).
      if (u->operandIndex() != 0) return false;
    } else if (user->opcode() == Opcode::Store) {
      if (user->operand(0)->type() != A->allocatedType()) return false;
      // Address must be operand 1 (we never want the value side).
      if (u->operandIndex() != 1) return false;
    } else {
      return false;
    }
  }
  return true;
}

void Mem2RegPass::collect(IRFunction &f, std::vector<Info> &out) {
  unsigned nextId = 0;
  for (auto &bbu : f.blocks()) {
    for (auto &Iu : bbu->instructions()) {
      if (Iu->opcode() != Opcode::Alloca) continue;
      auto *A = static_cast<AllocaInst *>(Iu.get());
      if (!isPromotable(A)) continue;
      Info info;
      info.alloc = A;
      info.ty = A->allocatedType();
      info.id = nextId++;
      // Collect defining blocks.
      std::unordered_set<BasicBlock *> defs;
      for (Use *u = A->useList(); u; u = u->next_) {
        Instruction *user = u->user();
        if (user->opcode() == Opcode::Store)
          if (defs.insert(user->parent()).second)
            info.definingBlocks.push_back(user->parent());
      }
      out.push_back(std::move(info));
    }
  }
}

void Mem2RegPass::insertPhis(IRFunction &f, std::vector<Info> &infos,
                              const DominatorTree &dt,
                              const DominanceFrontier &df) {
  for (auto &info : infos) {
    std::unordered_set<BasicBlock *> hasPhi;
    std::queue<BasicBlock *> work;
    std::unordered_set<BasicBlock *> inWork;
    for (BasicBlock *D : info.definingBlocks) {
      work.push(D);
      inWork.insert(D);
    }
    while (!work.empty()) {
      BasicBlock *B = work.front(); work.pop();
      for (BasicBlock *Y : df.df(B)) {
        if (hasPhi.insert(Y).second) {
          // Insert a phi for `info` at the start of Y.
          auto phi = std::make_unique<PhiInst>(info.ty,
                                               info.alloc->name() + ".phi");
          PhiInst *phiPtr = phi.get();
          // Prepend (after existing phis) at the beginning of Y.
          auto it = Y->instructions().begin();
          while (it != Y->instructions().end() &&
                 (*it)->opcode() == Opcode::Phi)
            ++it;
          Y->insertBefore(it, std::move(phi));
          info.phis[Y] = phiPtr;

          if (inWork.insert(Y).second) work.push(Y);
        }
      }
    }
  }
}

void Mem2RegPass::renameBlock(BasicBlock *bb, std::vector<Info> &infos,
                              std::vector<std::vector<Value *>> &stacks,
                              const DominatorTree &dt,
                              std::unordered_set<BasicBlock *> &visited) {
  if (!visited.insert(bb).second) return;

  // 1) For any phi we inserted at this block, push it onto the stack.
  std::vector<unsigned> pushedThisBlock;
  for (auto &info : infos) {
    auto it = info.phis.find(bb);
    if (it != info.phis.end()) {
      stacks[info.id].push_back(it->second);
      pushedThisBlock.push_back(info.id);
    }
  }

  // 2) Walk the block, replacing loads and remembering stores.
  auto &insts = bb->instructions();
  for (auto it = insts.begin(); it != insts.end();) {
    Instruction *I = it->get();
    bool removed = false;
    if (I->opcode() == Opcode::Load) {
      // Is this a load from one of our promotable allocas?
      Value *addr = I->operand(0);
      for (auto &info : infos) {
        if (addr == info.alloc) {
          Value *cur = stacks[info.id].empty() ? nullptr
                                                : stacks[info.id].back();
          if (!cur) {
            // Undefined — treat as zero of the alloca's type.
            cur = info.alloc->parent()->parent()->module()->getConstantInt(
                info.ty, 0);
          }
          I->replaceAllUsesWith(cur);
          // Erase this load.
          auto next = std::next(it);
          bb->eraseInstruction(I);
          it = next;
          removed = true;
          break;
        }
      }
    } else if (I->opcode() == Opcode::Store) {
      Value *addr = I->operand(1);
      Value *val  = I->operand(0);
      for (auto &info : infos) {
        if (addr == info.alloc) {
          stacks[info.id].push_back(val);
          pushedThisBlock.push_back(info.id);
          auto next = std::next(it);
          bb->eraseInstruction(I);
          it = next;
          removed = true;
          break;
        }
      }
    }
    if (!removed) ++it;
  }

  // 3) For each successor S, fill in incoming values for any phi placed at S for promotable allocas.
  for (BasicBlock *S : bb->successors()) {
    for (auto &info : infos) {
      auto it = info.phis.find(S);
      if (it == info.phis.end()) continue;
      Value *cur = stacks[info.id].empty() ? nullptr
                                            : stacks[info.id].back();
      if (!cur) {
        cur = info.alloc->parent()->parent()->module()->getConstantInt(
            info.ty, 0);
      }
      it->second->addIncoming(cur, bb);
    }
  }

  // 4) Recurse on dominator children.
  for (BasicBlock *child : dt.domChildren(bb)) {
    renameBlock(child, infos, stacks, dt, visited);
  }

  // 5) Pop everything pushed in this block.
  for (unsigned id : pushedThisBlock) stacks[id].pop_back();
}

void Mem2RegPass::rename(IRFunction &f, std::vector<Info> &infos,
                          const DominatorTree &dt) {
  std::vector<std::vector<Value *>> stacks(infos.size());
  std::unordered_set<BasicBlock *> visited;
  if (f.entry()) renameBlock(f.entry(), infos, stacks, dt, visited);
}

bool Mem2RegPass::run(IRFunction &f) {
  std::vector<Info> infos;
  collect(f, infos);
  if (infos.empty()) return false;

  DominatorTree dt;     dt.compute(f);
  DominanceFrontier df; df.compute(f, dt);

  insertPhis(f, infos, dt, df);
  rename(f, infos, dt);

  // Erase the (now-dead) allocas.
  for (auto &info : infos) {
    BasicBlock *parent = info.alloc->parent();
    if (parent) parent->eraseInstruction(info.alloc);
  }
  return true;
}

}

std::unique_ptr<FunctionPass> createMem2RegPass() {
  return std::make_unique<Mem2RegPass>();
}

} // namespace myotis
