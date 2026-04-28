#include "myotis/ir/Function.h"

#include "myotis/ir/Module.h"

#include <algorithm>
#include <unordered_set>

namespace myotis {

// ---------------------------------------------------------------------------
// BasicBlock
// ---------------------------------------------------------------------------
Instruction *BasicBlock::append(std::unique_ptr<Instruction> I) {
  Instruction *raw = I.get();
  raw->setParent(this);
  insts_.push_back(std::move(I));
  return raw;
}

Instruction *BasicBlock::insertBefore(InstList::iterator it,
                                      std::unique_ptr<Instruction> I) {
  Instruction *raw = I.get();
  raw->setParent(this);
  insts_.insert(it, std::move(I));
  return raw;
}

std::unique_ptr<Instruction>
BasicBlock::removeInstruction(Instruction *I) {
  for (auto it = insts_.begin(); it != insts_.end(); ++it) {
    if (it->get() == I) {
      auto owned = std::move(*it);
      insts_.erase(it);
      owned->setParent(nullptr);
      return owned;
    }
  }
  return nullptr;
}

void BasicBlock::eraseInstruction(Instruction *I) {
  auto owned = removeInstruction(I);
  if (owned) owned->dropAllReferences();
  // owned destructs at scope-end, freeing the instruction.
}

std::vector<BasicBlock *> BasicBlock::predecessors() const {
  std::unordered_set<BasicBlock *> seen;
  std::vector<BasicBlock *> result;
  for (Use *u = useList(); u; u = u->next_) {
    Instruction *user = u->user();
    if (!user || !user->isTerminator()) continue;
    BasicBlock *pred = user->parent();
    if (pred && seen.insert(pred).second) result.push_back(pred);
  }
  return result;
}

// ---------------------------------------------------------------------------
// IRFunction
// ---------------------------------------------------------------------------
IRFunction::IRFunction(IRModule *mod, std::string name, const Type *retTy,
                       std::vector<const Type *> paramTypes,
                       std::vector<std::string> paramNames, bool isExternal)
    : Value(ValueKind::GlobalFunction, retTy, std::move(name)), mod_(mod),
      isExternal_(isExternal) {
  args_.reserve(paramTypes.size());
  for (unsigned i = 0; i < paramTypes.size(); ++i) {
    std::string n = i < paramNames.size() ? paramNames[i]
                                          : ("arg" + std::to_string(i));
    args_.push_back(std::make_unique<Argument>(paramTypes[i], std::move(n),
                                               this, i));
  }
}

BasicBlock *IRFunction::appendBlock(std::string name) {
  auto bb = std::make_unique<BasicBlock>(std::move(name), this);
  BasicBlock *raw = bb.get();
  blocks_.push_back(std::move(bb));
  return raw;
}

BasicBlock *IRFunction::insertBlockBefore(BasicBlock *before,
                                          std::string name) {
  auto bb = std::make_unique<BasicBlock>(std::move(name), this);
  BasicBlock *raw = bb.get();
  for (auto it = blocks_.begin(); it != blocks_.end(); ++it) {
    if (it->get() == before) {
      blocks_.insert(it, std::move(bb));
      return raw;
    }
  }
  blocks_.push_back(std::move(bb));
  return raw;
}

void IRFunction::eraseBlock(BasicBlock *target) {
  // Drop references for all instructions, then remove the block.
  for (auto &I : target->instructions()) I->dropAllReferences();
  blocks_.remove_if([&](const std::unique_ptr<BasicBlock> &b) {
    return b.get() == target;
  });
}

void IRFunction::renumber() {
  unsigned id = 0;
  for (auto &a : args_) a->setId(id++);
  for (auto &bb : blocks_) {
    bb->setId(id++);
    for (auto &I : bb->instructions()) I->setId(id++);
  }
}

} // namespace myotis
