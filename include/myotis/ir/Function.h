// myotis/ir/Function.h
#pragma once

#include "myotis/ir/Value.h"

#include <list>
#include <memory>
#include <string>
#include <vector>

namespace myotis {

class IRFunction;
class IRModule;

// ---------------------------------------------------------------------------
// BasicBlock — a straight-line sequence of instructions ending with a
// terminator. Predecessors are computed on demand from the use list.
// ---------------------------------------------------------------------------
class BasicBlock final : public Value {
public:
  explicit BasicBlock(std::string name, IRFunction *parent = nullptr)
      : Value(ValueKind::BasicBlock, Type::getVoidTy(), std::move(name)),
        parent_(parent) {}

  IRFunction *parent() const { return parent_; }
  void setParent(IRFunction *f) { parent_ = f; }

  // Instruction list (owns instructions).
  using InstList = std::list<std::unique_ptr<Instruction>>;
  InstList &instructions() { return insts_; }
  const InstList &instructions() const { return insts_; }

  bool empty() const { return insts_.empty(); }
  Instruction *terminator() const {
    if (insts_.empty()) return nullptr;
    Instruction *I = insts_.back().get();
    return I->isTerminator() ? I : nullptr;
  }

  // Append/insert/remove. The block takes ownership of the instruction.
  Instruction *append(std::unique_ptr<Instruction> I);
  // Insert before iterator `it`. Returns the raw pointer.
  Instruction *insertBefore(InstList::iterator it,
                            std::unique_ptr<Instruction> I);

  // Remove an instruction from this block's instruction list and return
  // ownership. The instruction's operands are *not* dropped.
  std::unique_ptr<Instruction> removeInstruction(Instruction *I);

  // Erase (remove + drop references + delete).
  void eraseInstruction(Instruction *I);

  // Predecessors: compute by walking the use list of this block. The result
  // is deduplicated.
  std::vector<BasicBlock *> predecessors() const;

  // Successors of this block (delegates to terminator).
  std::vector<BasicBlock *> successors() const {
    if (auto *T = terminator()) return T->successors();
    return {};
  }

private:
  IRFunction *parent_;
  InstList insts_;
};

// ---------------------------------------------------------------------------
// IRFunction
// ---------------------------------------------------------------------------
class IRFunction final : public Value {
public:
  IRFunction(IRModule *mod, std::string name, const Type *retTy,
             std::vector<const Type *> paramTypes,
             std::vector<std::string> paramNames, bool isExternal);

  IRModule *module() const { return mod_; }

  const Type *returnType() const { return type_; }

  unsigned numParams() const { return static_cast<unsigned>(args_.size()); }
  Argument *arg(unsigned i) const { return args_[i].get(); }
  const std::vector<std::unique_ptr<Argument>> &args() const { return args_; }

  bool isExternal() const { return isExternal_; }
  void setExternal(bool e) { isExternal_ = e; }

  // Owning list of basic blocks. The first block is the entry.
  using BlockList = std::list<std::unique_ptr<BasicBlock>>;
  BlockList &blocks() { return blocks_; }
  const BlockList &blocks() const { return blocks_; }

  BasicBlock *entry() const {
    return blocks_.empty() ? nullptr : blocks_.front().get();
  }

  BasicBlock *appendBlock(std::string name);
  BasicBlock *insertBlockBefore(BasicBlock *before, std::string name);

  void eraseBlock(BasicBlock *bb);

  // Re-numbers all SSA values in the function (instructions and blocks)
  // for printing or for downstream passes that need stable IDs.
  void renumber();

private:
  IRModule *mod_;
  std::vector<std::unique_ptr<Argument>> args_;
  BlockList blocks_;
  bool isExternal_;
};

} // namespace myotis
