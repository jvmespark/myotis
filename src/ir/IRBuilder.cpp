#include "myotis/ir/IRBuilder.h"

#include <cassert>

namespace myotis {

template <typename T> T *IRBuilder::insert(std::unique_ptr<T> inst) {
  assert(bb_ && "IRBuilder has no insertion block");
  T *raw = inst.get();
  if (insertBeforeTerminator_ && bb_->terminator()) {
    auto it = std::prev(bb_->instructions().end());
    bb_->insertBefore(it, std::move(inst));
  } else {
    bb_->append(std::move(inst));
  }
  return raw;
}

Instruction *IRBuilder::createBinOp(Opcode op, Value *l, Value *r,
                                    std::string name) {
  auto I = std::make_unique<Instruction>(op, l->type(), std::move(name));
  I->addOperand(l);
  I->addOperand(r);
  return insert(std::move(I));
}

Instruction *IRBuilder::createICmp(Opcode op, Value *l, Value *r,
                                   std::string name) {
  auto I = std::make_unique<Instruction>(op, Type::getInt1Ty(), std::move(name));
  I->addOperand(l);
  I->addOperand(r);
  return insert(std::move(I));
}

Instruction *IRBuilder::createNeg(Value *v, std::string name) {
  auto I = std::make_unique<Instruction>(Opcode::Neg, v->type(),
                                         std::move(name));
  I->addOperand(v);
  return insert(std::move(I));
}

Instruction *IRBuilder::createNot(Value *v, std::string name) {
  auto I = std::make_unique<Instruction>(Opcode::Not, v->type(),
                                         std::move(name));
  I->addOperand(v);
  return insert(std::move(I));
}

Instruction *IRBuilder::createZExt(Value *v, const Type *ty, std::string name) {
  auto I = std::make_unique<Instruction>(Opcode::ZExt, ty, std::move(name));
  I->addOperand(v);
  return insert(std::move(I));
}

Instruction *IRBuilder::createSExt(Value *v, const Type *ty, std::string name) {
  auto I = std::make_unique<Instruction>(Opcode::SExt, ty, std::move(name));
  I->addOperand(v);
  return insert(std::move(I));
}

Instruction *IRBuilder::createTrunc(Value *v, const Type *ty,
                                    std::string name) {
  auto I = std::make_unique<Instruction>(Opcode::Trunc, ty, std::move(name));
  I->addOperand(v);
  return insert(std::move(I));
}

AllocaInst *IRBuilder::createAlloca(const Type *allocatedTy, std::string name) {
  auto I = std::make_unique<AllocaInst>(allocatedTy, std::move(name));
  return insert(std::move(I));
}

Instruction *IRBuilder::createLoad(const Type *loadedTy, Value *ptr,
                                   std::string name) {
  auto I = std::make_unique<Instruction>(Opcode::Load, loadedTy,
                                         std::move(name));
  I->addOperand(ptr);
  return insert(std::move(I));
}

Instruction *IRBuilder::createStore(Value *val, Value *ptr) {
  auto I = std::make_unique<Instruction>(Opcode::Store, Type::getVoidTy());
  I->addOperand(val);
  I->addOperand(ptr);
  return insert(std::move(I));
}

Instruction *IRBuilder::createBr(BasicBlock *target) {
  auto I = std::make_unique<Instruction>(Opcode::Br, Type::getVoidTy());
  I->addOperand(target);
  return insert(std::move(I));
}

Instruction *IRBuilder::createCondBr(Value *cond, BasicBlock *thenBB,
                                     BasicBlock *elseBB) {
  auto I = std::make_unique<Instruction>(Opcode::CondBr, Type::getVoidTy());
  I->addOperand(cond);
  I->addOperand(thenBB);
  I->addOperand(elseBB);
  return insert(std::move(I));
}

Instruction *IRBuilder::createReturn(Value *v) {
  auto I = std::make_unique<Instruction>(Opcode::Return, Type::getVoidTy());
  if (v) I->addOperand(v);
  return insert(std::move(I));
}

PhiInst *IRBuilder::createPhi(const Type *ty, std::string name) {
  auto I = std::make_unique<PhiInst>(ty, std::move(name));
  PhiInst *raw = I.get();
  // Phis are inserted at the *beginning* of a block, before any non-phi.
  assert(bb_ && "IRBuilder has no insertion block");
  auto it = bb_->instructions().begin();
  while (it != bb_->instructions().end() && (*it)->opcode() == Opcode::Phi)
    ++it;
  bb_->insertBefore(it, std::move(I));
  return raw;
}

Instruction *IRBuilder::createCall(IRFunction *callee,
                                   std::vector<Value *> args,
                                   std::string name) {
  auto I = std::make_unique<CallInst>(callee->returnType(), callee,
                                      std::move(name));
  // Operand 0 is the callee for printing/uniformity.
  I->addOperand(callee);
  for (Value *a : args) I->addOperand(a);
  return insert(std::move(I));
}

} // namespace myotis
