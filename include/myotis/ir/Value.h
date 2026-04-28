// myotis/ir/Value.h
//
// SSA Value hierarchy. Loosely modeled on LLVM's value graph:
//
//   Value (abstract): kind enum, type, name, def-use list
//     ConstantInt, Argument, GlobalFunction, Instruction*
//
//   Instruction (lives inside a BasicBlock; carries operand list)
//     - Each operand is a Use that maintains a reverse edge so that we can
//       enumerate all consumers of any given Value (Replace-All-Uses-With,
//       DCE, GVN, etc. all need this).
//
#pragma once

#include "myotis/ir/Type.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace myotis {

class Value;
class Instruction;
class BasicBlock;
class IRFunction;
class IRModule;

// ---------------------------------------------------------------------------
// Use: a single operand slot on an Instruction. Forms a doubly-linked list
// hanging off Value::uses_, so RAUW is O(#uses).
// ---------------------------------------------------------------------------
class Use {
public:
  Use(Instruction *user, unsigned operandIdx)
      : user_(user), idx_(operandIdx) {}

  Use(const Use &) = delete;
  Use &operator=(const Use &) = delete;

  ~Use();

  Value *get() const { return value_; }
  void set(Value *v);

  Instruction *user() const { return user_; }
  unsigned operandIndex() const { return idx_; }

  // Linked-list pointers; managed by Value.
  Use *next_ = nullptr;
  Use *prev_ = nullptr;

private:
  Value *value_ = nullptr;
  Instruction *user_;
  unsigned idx_;
};

// ---------------------------------------------------------------------------
// Value
// ---------------------------------------------------------------------------
enum class ValueKind {
  ConstantInt,
  Argument,
  GlobalFunction,
  Instruction,
  BasicBlock,
};

class Value {
public:
  Value(ValueKind k, const Type *ty, std::string name = {})
      : kind_(k), type_(ty), name_(std::move(name)) {}
  virtual ~Value() = default;

  ValueKind kind() const { return kind_; }
  const Type *type() const { return type_; }

  const std::string &name() const { return name_; }
  void setName(std::string n) { name_ = std::move(n); }

  // Numeric IDs are assigned during print/walk to give SSA names like %3.
  unsigned id() const { return id_; }
  void setId(unsigned i) { id_ = i; }

  // Use-list management.
  void addUse(Use *u);
  void removeUse(Use *u);

  Use *useList() const { return uses_; }
  bool hasUses() const { return uses_ != nullptr; }
  unsigned numUses() const;

  // Replace every operand referencing this with `v`.
  void replaceAllUsesWith(Value *v);

  bool isInstruction() const { return kind_ == ValueKind::Instruction; }
  bool isConstant() const { return kind_ == ValueKind::ConstantInt; }
  bool isArgument() const { return kind_ == ValueKind::Argument; }

protected:
  ValueKind kind_;
  const Type *type_;
  std::string name_;
  unsigned id_ = 0;
  Use *uses_ = nullptr;
};

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------
class ConstantInt final : public Value {
public:
  static ConstantInt *get(IRModule &m, const Type *ty, std::int64_t v);

  std::int64_t value() const { return value_; }

private:
  ConstantInt(const Type *ty, std::int64_t v)
      : Value(ValueKind::ConstantInt, ty), value_(v) {}
  friend class IRModule;
  std::int64_t value_;
};

// ---------------------------------------------------------------------------
// Argument
// ---------------------------------------------------------------------------
class Argument final : public Value {
public:
  Argument(const Type *ty, std::string name, IRFunction *parent, unsigned idx)
      : Value(ValueKind::Argument, ty, std::move(name)),
        parent_(parent), index_(idx) {}

  IRFunction *parent() const { return parent_; }
  unsigned argIndex() const { return index_; }

private:
  IRFunction *parent_;
  unsigned index_;
};

// ---------------------------------------------------------------------------
// Instruction opcodes
// ---------------------------------------------------------------------------
enum class Opcode {
  // Arithmetic
  Add, Sub, Mul, SDiv, SRem,
  // Bitwise / logical
  And, Or, Xor, Shl, AShr,
  // Comparison (returns i1)
  ICmpEq, ICmpNe, ICmpSlt, ICmpSle, ICmpSgt, ICmpSge,
  // Unary
  Neg, Not,
  // Memory
  Alloca, Load, Store,
  // Control flow
  Br, CondBr, Return,
  // Misc
  Phi, Call,
  // Type conversion
  ZExt, SExt, Trunc,
  // Vector operations (post-SLP)
  VecAdd, VecSub, VecMul, VecAnd, VecOr, VecXor,
  VecBuild,    // assemble lanes from N scalar operands
  VecExtract,  // operand 0: vector, operand 1 (constantint): lane
};

const char *opcodeName(Opcode op);
bool opcodeIsTerminator(Opcode op);
bool opcodeIsBinaryArith(Opcode op);
bool opcodeIsCommutative(Opcode op);
bool opcodeHasSideEffects(Opcode op);
bool opcodeIsCompare(Opcode op);

// ---------------------------------------------------------------------------
// Instruction
// ---------------------------------------------------------------------------
class Instruction : public Value {
public:
  Instruction(Opcode op, const Type *ty, std::string name = {})
      : Value(ValueKind::Instruction, ty, std::move(name)), opcode_(op) {}

  ~Instruction() override;

  Opcode opcode() const { return opcode_; }
  void setOpcode(Opcode op) { opcode_ = op; }

  BasicBlock *parent() const { return parent_; }
  void setParent(BasicBlock *bb) { parent_ = bb; }

  // Operand access.
  unsigned numOperands() const { return static_cast<unsigned>(operands_.size()); }
  Value *operand(unsigned i) const { return operands_[i]->get(); }
  void setOperand(unsigned i, Value *v) { operands_[i]->set(v); }

  // Append an operand (used during construction).
  void addOperand(Value *v);

  bool isTerminator() const { return opcodeIsTerminator(opcode_); }

  // Iterator helpers for terminator successors. Default: return all
  // operands that point to BasicBlock values (works for Br/CondBr; Return
  // has no successors).
  std::vector<BasicBlock *> successors() const;

  // CondBr / Br helpers.
  BasicBlock *getSuccessor(unsigned i) const;
  void setSuccessor(unsigned i, BasicBlock *bb);

  // Convenience: drop all uses (zero operands) — used during DCE/erase.
  void dropAllReferences();

protected:
  Opcode opcode_;
  BasicBlock *parent_ = nullptr;
  std::vector<std::unique_ptr<Use>> operands_;
};

// ---------------------------------------------------------------------------
// PHI node — a specialization with parallel lists of (value, predecessor).
// ---------------------------------------------------------------------------
class PhiInst final : public Instruction {
public:
  PhiInst(const Type *ty, std::string name = {})
      : Instruction(Opcode::Phi, ty, std::move(name)) {}

  void addIncoming(Value *v, BasicBlock *bb);

  unsigned numIncoming() const {
    return static_cast<unsigned>(incomingBlocks_.size());
  }
  Value *incomingValue(unsigned i) const { return operand(i); }
  BasicBlock *incomingBlock(unsigned i) const { return incomingBlocks_[i]; }

  void setIncomingBlock(unsigned i, BasicBlock *bb) { incomingBlocks_[i] = bb; }

  // Remove incoming edge from `bb`. Returns true if removed.
  bool removeIncomingFrom(BasicBlock *bb);

private:
  std::vector<BasicBlock *> incomingBlocks_;
};

// ---------------------------------------------------------------------------
// Call instruction
// ---------------------------------------------------------------------------
class CallInst final : public Instruction {
public:
  CallInst(const Type *retTy, IRFunction *callee, std::string name = {})
      : Instruction(Opcode::Call, retTy, std::move(name)), callee_(callee) {}

  IRFunction *callee() const { return callee_; }

private:
  IRFunction *callee_;
};

// ---------------------------------------------------------------------------
// Alloca instruction (records the type of the slot being allocated)
// ---------------------------------------------------------------------------
class AllocaInst final : public Instruction {
public:
  AllocaInst(const Type *allocatedTy, std::string name = {})
      : Instruction(Opcode::Alloca, Type::getPtrTy(), std::move(name)),
        allocatedTy_(allocatedTy) {}

  const Type *allocatedType() const { return allocatedTy_; }

private:
  const Type *allocatedTy_;
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
inline bool isa_phi(const Instruction *I) { return I && I->opcode() == Opcode::Phi; }
inline PhiInst *as_phi(Instruction *I) {
  return isa_phi(I) ? static_cast<PhiInst *>(I) : nullptr;
}

} // namespace myotis
