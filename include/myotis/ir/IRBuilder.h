// myotis/ir/IRBuilder.h
#pragma once

#include "myotis/ir/Function.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"

#include <string>

namespace myotis {

class IRBuilder {
public:
  explicit IRBuilder(IRModule &m) : mod_(m) {}

  IRModule &module() { return mod_; }

  void setInsertPoint(BasicBlock *bb) {
    bb_ = bb;
    insertBeforeTerminator_ = false;
  }

  // Insert at the *end* of bb; if the block already has a terminator, the
  // new instruction is placed just before it (used during phi-construction).
  void setInsertPointBeforeTerminator(BasicBlock *bb) {
    bb_ = bb;
    insertBeforeTerminator_ = true;
  }

  BasicBlock *insertBlock() const { return bb_; }

  // Constants
  ConstantInt *getInt(const Type *ty, std::int64_t v) {
    return mod_.getConstantInt(ty, v);
  }
  ConstantInt *getInt32(std::int32_t v) {
    return mod_.getConstantInt(Type::getInt32Ty(), v);
  }
  ConstantInt *getInt1(bool v) {
    return mod_.getConstantInt(Type::getInt1Ty(), v ? 1 : 0);
  }

  // Arithmetic / bitwise
  Instruction *createBinOp(Opcode op, Value *l, Value *r, std::string name = {});
  Instruction *createICmp(Opcode op, Value *l, Value *r, std::string name = {});
  Instruction *createNeg(Value *v, std::string name = {});
  Instruction *createNot(Value *v, std::string name = {});

  // Conversions
  Instruction *createZExt(Value *v, const Type *ty, std::string name = {});
  Instruction *createSExt(Value *v, const Type *ty, std::string name = {});
  Instruction *createTrunc(Value *v, const Type *ty, std::string name = {});

  // Memory
  AllocaInst *createAlloca(const Type *allocatedTy, std::string name = {});
  Instruction *createLoad(const Type *loadedTy, Value *ptr, std::string name = {});
  Instruction *createStore(Value *val, Value *ptr);

  // Control flow
  Instruction *createBr(BasicBlock *target);
  Instruction *createCondBr(Value *cond, BasicBlock *thenBB, BasicBlock *elseBB);
  Instruction *createReturn(Value *v); // v may be nullptr for void

  // Phi & call
  PhiInst *createPhi(const Type *ty, std::string name = {});
  Instruction *createCall(IRFunction *callee, std::vector<Value *> args,
                          std::string name = {});

private:
  IRModule &mod_;
  BasicBlock *bb_ = nullptr;
  bool insertBeforeTerminator_ = false;

  // Helper that appends a freshly-built instruction to the current block.
  template <typename T> T *insert(std::unique_ptr<T> inst);
};

} // namespace myotis
