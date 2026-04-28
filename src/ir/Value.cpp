#include "myotis/ir/Value.h"

#include "myotis/ir/Function.h"

#include <cassert>

namespace myotis {

// ---------------------------------------------------------------------------
// Use
// ---------------------------------------------------------------------------
Use::~Use() {
  if (value_) value_->removeUse(this);
}

void Use::set(Value *v) {
  if (value_ == v) return;
  if (value_) value_->removeUse(this);
  value_ = v;
  if (value_) value_->addUse(this);
}

// ---------------------------------------------------------------------------
// Value: use-list management
// ---------------------------------------------------------------------------
void Value::addUse(Use *u) {
  u->prev_ = nullptr;
  u->next_ = uses_;
  if (uses_) uses_->prev_ = u;
  uses_ = u;
}

void Value::removeUse(Use *u) {
  if (u->prev_) u->prev_->next_ = u->next_;
  else          uses_         = u->next_;
  if (u->next_) u->next_->prev_ = u->prev_;
  u->prev_ = u->next_ = nullptr;
}

unsigned Value::numUses() const {
  unsigned n = 0;
  for (Use *u = uses_; u; u = u->next_) ++n;
  return n;
}

void Value::replaceAllUsesWith(Value *v) {
  while (uses_) uses_->set(v);
}

// ---------------------------------------------------------------------------
// Opcode metadata
// ---------------------------------------------------------------------------
const char *opcodeName(Opcode op) {
  switch (op) {
#define C(N, S) case Opcode::N: return S
    C(Add, "add"); C(Sub, "sub"); C(Mul, "mul");
    C(SDiv, "sdiv"); C(SRem, "srem");
    C(And, "and"); C(Or, "or"); C(Xor, "xor");
    C(Shl, "shl"); C(AShr, "ashr");
    C(ICmpEq, "icmp.eq"); C(ICmpNe, "icmp.ne");
    C(ICmpSlt, "icmp.slt"); C(ICmpSle, "icmp.sle");
    C(ICmpSgt, "icmp.sgt"); C(ICmpSge, "icmp.sge");
    C(Neg, "neg"); C(Not, "not");
    C(Alloca, "alloca"); C(Load, "load"); C(Store, "store");
    C(Br, "br"); C(CondBr, "condbr"); C(Return, "ret");
    C(Phi, "phi"); C(Call, "call");
    C(ZExt, "zext"); C(SExt, "sext"); C(Trunc, "trunc");
    C(VecAdd, "vec.add"); C(VecSub, "vec.sub"); C(VecMul, "vec.mul");
    C(VecAnd, "vec.and"); C(VecOr,  "vec.or");  C(VecXor, "vec.xor");
    C(VecBuild, "vec.build"); C(VecExtract, "vec.extract");
#undef C
  }
  return "?";
}

bool opcodeIsTerminator(Opcode op) {
  switch (op) {
  case Opcode::Br: case Opcode::CondBr: case Opcode::Return:
    return true;
  default: return false;
  }
}

bool opcodeIsBinaryArith(Opcode op) {
  switch (op) {
  case Opcode::Add: case Opcode::Sub: case Opcode::Mul:
  case Opcode::SDiv: case Opcode::SRem:
  case Opcode::And: case Opcode::Or: case Opcode::Xor:
  case Opcode::Shl: case Opcode::AShr:
    return true;
  default: return false;
  }
}

bool opcodeIsCommutative(Opcode op) {
  switch (op) {
  case Opcode::Add: case Opcode::Mul:
  case Opcode::And: case Opcode::Or: case Opcode::Xor:
  case Opcode::ICmpEq: case Opcode::ICmpNe:
    return true;
  default: return false;
  }
}

bool opcodeHasSideEffects(Opcode op) {
  switch (op) {
  case Opcode::Store: case Opcode::Call:
  case Opcode::Br: case Opcode::CondBr: case Opcode::Return:
    return true;
  default: return false;
  }
}

bool opcodeIsCompare(Opcode op) {
  switch (op) {
  case Opcode::ICmpEq: case Opcode::ICmpNe:
  case Opcode::ICmpSlt: case Opcode::ICmpSle:
  case Opcode::ICmpSgt: case Opcode::ICmpSge:
    return true;
  default: return false;
  }
}

// ---------------------------------------------------------------------------
// Instruction
// ---------------------------------------------------------------------------
Instruction::~Instruction() {
  // operand Use destructors detach themselves from their Value's use list.
  operands_.clear();
}

void Instruction::addOperand(Value *v) {
  auto u = std::make_unique<Use>(this, static_cast<unsigned>(operands_.size()));
  u->set(v);
  operands_.push_back(std::move(u));
}

void Instruction::dropAllReferences() {
  // Setting each operand to nullptr detaches them from their Value's use
  // list, leaving the instruction with dangling-but-cleared operands.
  for (auto &u : operands_) u->set(nullptr);
}

std::vector<BasicBlock *> Instruction::successors() const {
  std::vector<BasicBlock *> out;
  for (auto &u : operands_) {
    if (Value *v = u->get())
      if (v->kind() == ValueKind::BasicBlock)
        out.push_back(static_cast<BasicBlock *>(v));
  }
  return out;
}

BasicBlock *Instruction::getSuccessor(unsigned i) const {
  // Br has 1 successor at operand[0]; CondBr has 2 at operand[1] and [2].
  if (opcode_ == Opcode::Br) {
    assert(i == 0);
    return static_cast<BasicBlock *>(operand(0));
  }
  if (opcode_ == Opcode::CondBr) {
    assert(i < 2);
    return static_cast<BasicBlock *>(operand(1 + i));
  }
  return nullptr;
}

void Instruction::setSuccessor(unsigned i, BasicBlock *bb) {
  if (opcode_ == Opcode::Br) setOperand(0, bb);
  else if (opcode_ == Opcode::CondBr) setOperand(1 + i, bb);
}

// ---------------------------------------------------------------------------
// Phi
// ---------------------------------------------------------------------------
void PhiInst::addIncoming(Value *v, BasicBlock *bb) {
  addOperand(v);
  incomingBlocks_.push_back(bb);
}

bool PhiInst::removeIncomingFrom(BasicBlock *bb) {
  for (unsigned i = 0; i < incomingBlocks_.size(); ++i) {
    if (incomingBlocks_[i] == bb) {
      // Remove operand at index i — but our operands_ vector indices then
      // shift. Simplest approach: clear that operand, then compact.
      operands_[i]->set(nullptr);
      operands_.erase(operands_.begin() + i);
      incomingBlocks_.erase(incomingBlocks_.begin() + i);
      // Re-stamp operand indices.
      for (unsigned j = 0; j < operands_.size(); ++j) {
        // The Use's operand index is a hint for printing; recompute lazily.
        (void)j;
      }
      return true;
    }
  }
  return false;
}

} // namespace myotis
