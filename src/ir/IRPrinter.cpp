#include "myotis/ir/IRPrinter.h"

#include "myotis/ir/Function.h"
#include "myotis/ir/Value.h"

#include <sstream>
#include <unordered_map>

namespace myotis {

namespace {

class Printer {
public:
  Printer(std::ostream &os) : os_(os) {}

  void run(const IRModule &m) {
    os_ << "; ModuleID = '" << m.name() << "'\n\n";
    for (auto &f : m.functions()) printFn(*f);
  }

  void printFn(const IRFunction &f) {
    // Assign IDs to all SSA values in the function for printing.
    nameMap_.clear();
    nextId_ = 0;
    for (auto &arg : f.args()) ensureName(arg.get());
    for (auto &bb : f.blocks()) {
      ensureName(bb.get());
      for (auto &I : bb->instructions()) {
        if (!I->type()->isVoid()) ensureName(I.get());
      }
    }

    if (f.isExternal()) os_ << "declare ";
    else                os_ << "define ";
    os_ << f.returnType()->str() << " @" << f.name() << "(";
    for (unsigned i = 0; i < f.numParams(); ++i) {
      if (i) os_ << ", ";
      os_ << f.arg(i)->type()->str() << ' ' << valueRef(f.arg(i));
    }
    os_ << ')';
    if (f.isExternal()) { os_ << "\n\n"; return; }
    os_ << " {\n";
    bool first = true;
    for (auto &bb : f.blocks()) {
      if (!first) os_ << '\n';
      first = false;
      os_ << blockRef(bb.get()) << ":\n";
      for (auto &I : bb->instructions()) printInst(*I);
    }
    os_ << "}\n\n";
  }

  void printInst(const Instruction &I) {
    os_ << "  ";
    if (!I.type()->isVoid())
      os_ << valueRef(&I) << " = ";

    switch (I.opcode()) {
    case Opcode::Phi: {
      os_ << "phi " << I.type()->str() << ' ';
      const PhiInst &P = static_cast<const PhiInst &>(I);
      for (unsigned i = 0; i < P.numIncoming(); ++i) {
        if (i) os_ << ", ";
        os_ << "[ " << valueRef(P.incomingValue(i)) << ", "
            << blockRef(P.incomingBlock(i)) << " ]";
      }
      break;
    }
    case Opcode::Br:
      os_ << "br label " << blockRef(static_cast<BasicBlock *>(I.operand(0)));
      break;
    case Opcode::CondBr:
      os_ << "br i1 " << valueRef(I.operand(0)) << ", label "
          << blockRef(static_cast<BasicBlock *>(I.operand(1)))
          << ", label "
          << blockRef(static_cast<BasicBlock *>(I.operand(2)));
      break;
    case Opcode::Return:
      if (I.numOperands() == 0) os_ << "ret void";
      else os_ << "ret " << I.operand(0)->type()->str() << ' '
               << valueRef(I.operand(0));
      break;
    case Opcode::Alloca: {
      const AllocaInst &A = static_cast<const AllocaInst &>(I);
      os_ << "alloca " << A.allocatedType()->str();
      break;
    }
    case Opcode::Load:
      os_ << "load " << I.type()->str() << ", ptr "
          << valueRef(I.operand(0));
      break;
    case Opcode::Store:
      os_ << "store " << I.operand(0)->type()->str() << ' '
          << valueRef(I.operand(0)) << ", ptr "
          << valueRef(I.operand(1));
      break;
    case Opcode::Call: {
      const CallInst &C = static_cast<const CallInst &>(I);
      os_ << "call " << I.type()->str() << " @" << C.callee()->name() << '(';
      for (unsigned i = 1; i < I.numOperands(); ++i) {
        if (i > 1) os_ << ", ";
        os_ << I.operand(i)->type()->str() << ' ' << valueRef(I.operand(i));
      }
      os_ << ')';
      break;
    }
    case Opcode::ZExt: case Opcode::SExt: case Opcode::Trunc:
      os_ << opcodeName(I.opcode()) << ' '
          << I.operand(0)->type()->str() << ' ' << valueRef(I.operand(0))
          << " to " << I.type()->str();
      break;
    case Opcode::Neg: case Opcode::Not:
      os_ << opcodeName(I.opcode()) << ' ' << I.type()->str() << ' '
          << valueRef(I.operand(0));
      break;
    case Opcode::VecBuild: {
      os_ << "vec.build " << I.type()->str() << ' ';
      for (unsigned i = 0; i < I.numOperands(); ++i) {
        if (i) os_ << ", ";
        os_ << valueRef(I.operand(i));
      }
      break;
    }
    case Opcode::VecExtract:
      os_ << "vec.extract " << I.operand(0)->type()->str() << ' '
          << valueRef(I.operand(0)) << ", " << valueRef(I.operand(1));
      break;
    case Opcode::VecAdd: case Opcode::VecSub: case Opcode::VecMul:
    case Opcode::VecAnd: case Opcode::VecOr:  case Opcode::VecXor:
      os_ << opcodeName(I.opcode()) << ' ' << I.type()->str() << ' '
          << valueRef(I.operand(0)) << ", " << valueRef(I.operand(1));
      break;
    default:
      os_ << opcodeName(I.opcode()) << ' ' << I.type()->str() << ' '
          << valueRef(I.operand(0)) << ", " << valueRef(I.operand(1));
      break;
    }
    os_ << "\n";
  }

private:
  std::ostream &os_;
  std::unordered_map<const Value *, unsigned> nameMap_;
  unsigned nextId_ = 0;

  void ensureName(const Value *v) {
    if (nameMap_.find(v) != nameMap_.end()) return;
    nameMap_[v] = nextId_++;
  }

  std::string valueRef(const Value *v) {
    if (auto *c = dynamic_cast<const ConstantInt *>(v))
      return std::to_string(c->value());
    auto it = nameMap_.find(v);
    if (it == nameMap_.end()) ensureName(v), it = nameMap_.find(v);
    if (!v->name().empty())
      return "%" + v->name() + "." + std::to_string(it->second);
    return "%" + std::to_string(it->second);
  }

  std::string blockRef(const BasicBlock *bb) {
    auto it = nameMap_.find(bb);
    if (it == nameMap_.end()) ensureName(bb), it = nameMap_.find(bb);
    if (!bb->name().empty())
      return "%" + bb->name() + "." + std::to_string(it->second);
    return "%bb" + std::to_string(it->second);
  }
};

} // namespace

std::string printModule(const IRModule &m) {
  std::ostringstream os;
  Printer(os).run(m);
  return os.str();
}

void printModule(std::ostream &os, const IRModule &m) { Printer(os).run(m); }

void printFunction(std::ostream &os, const IRFunction &f) {
  Printer p(os);
  p.printFn(f);
}

} // namespace myotis
