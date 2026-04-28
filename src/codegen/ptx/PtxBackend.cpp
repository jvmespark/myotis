// PtxBackend.cpp — emit NVIDIA PTX (Parallel Thread eXecution) assembly.
//
// PTX is a virtual ISA: it has unbounded virtual registers and the driver
// performs register allocation. Consequently, this backend doesn't use
// our linear-scan allocator or list scheduler — it lowers each SSA value
// to a fresh PTX virtual register and emits a single instruction per IR op.
//
// Convention used:
//   - Every function with parameters uses a per-function `.param` section.
//   - Functions named "kernel_*" are emitted as `.visible .entry`. Others
//     are `.visible .func`.
//   - Integer types map: i32 -> .b32, i64 -> .b64. We don't try to match
//     i1/i8/i16 below 32-bit precisely (they widen to .b32).

#include "myotis/codegen/Backend.h"
#include "myotis/ir/Function.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"

#include <ostream>
#include <sstream>
#include <unordered_map>

namespace myotis {

namespace {

class PtxBackend final : public Backend {
public:
  std::string name() const override { return "ptx"; }
  void emit(const IRModule &m, std::ostream &os) override;

private:
  void emitFunction(IRFunction &f, std::ostream &os);
};

class PtxEmitter {
public:
  PtxEmitter(IRFunction &f, std::ostream &os) : f_(f), os_(os) {}
  void run();

private:
  IRFunction &f_;
  std::ostream &os_;
  std::unordered_map<Value *, std::string> regOf_;
  std::unordered_map<BasicBlock *, std::string> labelOf_;
  unsigned nextReg_ = 0;

  // PTX type for an IR value.
  static const char *ptxType(const Type *t) {
    if (t->isPtr()) return ".u64";
    if (t->isInt()) {
      switch (t->bitWidth()) {
      case 64: return ".b64";
      case 32: return ".b32";
      case 16: return ".b16";
      case 8:  return ".b8";
      default: return ".pred"; // i1
      }
    }
    return ".b32";
  }

  // PTX register prefix matching the type (rd for 64, r for 32, rs for 16,
  // rc for 8, p for pred).
  static char regPrefix(const Type *t) {
    if (t->isPtr()) return 'd';
    if (t->isInt()) {
      switch (t->bitWidth()) {
      case 64: return 'd';
      case 32: return 'r';
      case 16: return 's';
      case 8:  return 'c';
      default: return 'p';
      }
    }
    return 'r';
  }

  std::string newReg(const Type *t) {
    return std::string("%") + regPrefix(t) + std::to_string(nextReg_++);
  }

  std::string regFor(Value *v) {
    if (auto *c = dynamic_cast<ConstantInt *>(v))
      return std::to_string(c->value());
    auto it = regOf_.find(v);
    if (it != regOf_.end()) return it->second;
    std::string r = newReg(v->type());
    regOf_[v] = r;
    return r;
  }
};

void PtxEmitter::run() {
  if (f_.isExternal()) return;
  // Pre-assign register names for arguments and instructions so we can
  // emit register declarations up front (PTX requires this).
  for (unsigned i = 0; i < f_.numParams(); ++i) {
    regOf_[f_.arg(i)] = newReg(f_.arg(i)->type());
  }
  for (auto &bbu : f_.blocks()) {
    labelOf_[bbu.get()] = "BB_" + std::to_string(labelOf_.size());
    for (auto &Iu : bbu->instructions()) {
      if (!Iu->type()->isVoid()) regOf_[Iu.get()] = newReg(Iu->type());
    }
  }

  bool isKernel = f_.name().rfind("kernel_", 0) == 0;
  os_ << (isKernel ? ".visible .entry " : ".visible .func ") << f_.name();

  // Param list.
  if (f_.numParams() || (!isKernel && !f_.returnType()->isVoid())) {
    os_ << "(";
    if (!isKernel && !f_.returnType()->isVoid()) {
      os_ << "  .param" << ptxType(f_.returnType()) << " ret";
      if (f_.numParams()) os_ << ",";
      os_ << "\n";
    }
    for (unsigned i = 0; i < f_.numParams(); ++i) {
      os_ << "  .param" << ptxType(f_.arg(i)->type()) << " p" << i;
      if (i + 1 < f_.numParams()) os_ << ",";
      os_ << "\n";
    }
    os_ << ")\n";
  }
  os_ << "{\n";

  // Register declarations (one per used type).
  os_ << "  .reg .b8 %c<" << nextReg_ << ">;\n";
  os_ << "  .reg .b16 %s<" << nextReg_ << ">;\n";
  os_ << "  .reg .b32 %r<" << nextReg_ << ">;\n";
  os_ << "  .reg .b64 %d<" << nextReg_ << ">;\n";
  os_ << "  .reg .pred %p<" << nextReg_ << ">;\n\n";

  // Load arguments out of param space.
  for (unsigned i = 0; i < f_.numParams(); ++i) {
    Argument *a = f_.arg(i);
    os_ << "  ld.param" << ptxType(a->type()) << " " << regOf_[a]
        << ", [p" << i << "];\n";
  }

  for (auto &bbu : f_.blocks()) {
    BasicBlock *bb = bbu.get();
    os_ << labelOf_[bb] << ":\n";
    for (auto &Iu : bb->instructions()) {
      Instruction *I = Iu.get();
      const char *t = ptxType(I->type());
      switch (I->opcode()) {
      case Opcode::Add:
        os_ << "  add" << t << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ", " << regFor(I->operand(1)) << ";\n";
        break;
      case Opcode::Sub:
        os_ << "  sub" << t << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ", " << regFor(I->operand(1)) << ";\n";
        break;
      case Opcode::Mul:
        os_ << "  mul.lo" << t << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ", " << regFor(I->operand(1)) << ";\n";
        break;
      case Opcode::SDiv:
        os_ << "  div.s" << (I->type()->bitWidth() == 64 ? "64" : "32")
            << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ", " << regFor(I->operand(1)) << ";\n";
        break;
      case Opcode::And: case Opcode::Or: case Opcode::Xor: {
        const char *m = (I->opcode()==Opcode::And) ? "and"
                       : (I->opcode()==Opcode::Or)  ? "or" : "xor";
        os_ << "  " << m << t << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ", " << regFor(I->operand(1)) << ";\n";
        break;
      }
      case Opcode::Shl:
        os_ << "  shl" << t << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ", " << regFor(I->operand(1)) << ";\n";
        break;
      case Opcode::AShr:
        os_ << "  shr.s" << (I->type()->bitWidth() == 64 ? "64" : "32")
            << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ", " << regFor(I->operand(1)) << ";\n";
        break;
      case Opcode::Neg:
        os_ << "  neg" << t << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ";\n";
        break;
      case Opcode::Not:
        os_ << "  not" << t << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ";\n";
        break;
      case Opcode::ICmpEq: case Opcode::ICmpNe: case Opcode::ICmpSlt:
      case Opcode::ICmpSle: case Opcode::ICmpSgt: case Opcode::ICmpSge: {
        const char *cc = "eq";
        switch (I->opcode()) {
        case Opcode::ICmpEq:  cc = "eq"; break;
        case Opcode::ICmpNe:  cc = "ne"; break;
        case Opcode::ICmpSlt: cc = "lt"; break;
        case Opcode::ICmpSle: cc = "le"; break;
        case Opcode::ICmpSgt: cc = "gt"; break;
        case Opcode::ICmpSge: cc = "ge"; break;
        default: break;
        }
        unsigned w = I->operand(0)->type()->bitWidth();
        os_ << "  setp." << cc << ".s" << (w == 64 ? "64" : "32")
            << " " << regFor(I) << ", "
            << regFor(I->operand(0)) << ", " << regFor(I->operand(1)) << ";\n";
        break;
      }
      case Opcode::ZExt: case Opcode::SExt: case Opcode::Trunc: {
        unsigned dw = I->type()->bitWidth();
        unsigned sw = I->operand(0)->type()->bitWidth();
        const char *kind = I->opcode() == Opcode::SExt ? "s" : "u";
        os_ << "  cvt." << (I->opcode()==Opcode::Trunc ? "" : kind)
            << (dw==64 ? "64" : "32")
            << "." << kind << (sw==64 ? "64" : "32")
            << " " << regFor(I) << ", " << regFor(I->operand(0)) << ";\n";
        break;
      }
      case Opcode::Br:
        os_ << "  bra " << labelOf_[static_cast<BasicBlock *>(I->operand(0))] << ";\n";
        break;
      case Opcode::CondBr:
        os_ << "  @" << regFor(I->operand(0)) << " bra "
            << labelOf_[static_cast<BasicBlock *>(I->operand(1))] << ";\n";
        os_ << "  bra "
            << labelOf_[static_cast<BasicBlock *>(I->operand(2))] << ";\n";
        break;
      case Opcode::Return:
        if (I->numOperands() == 1 && !isKernel) {
          os_ << "  st.param" << ptxType(I->operand(0)->type())
              << " [ret], " << regFor(I->operand(0)) << ";\n";
        }
        os_ << "  ret;\n";
        break;
      case Opcode::Call: {
        auto *C = static_cast<CallInst *>(I);
        os_ << "  call ";
        if (!I->type()->isVoid()) os_ << "(" << regFor(I) << "), ";
        os_ << C->callee()->name() << ", (";
        for (unsigned k = 1; k < I->numOperands(); ++k) {
          if (k > 1) os_ << ", ";
          os_ << regFor(I->operand(k));
        }
        os_ << ");\n";
        break;
      }
      case Opcode::Phi:
        os_ << "  // phi resolved by mov copies inserted at predecessors\n";
        break;
      default:
        os_ << "  // unsupported in PTX: " << opcodeName(I->opcode()) << "\n";
        break;
      }
    }
  }
  os_ << "}\n";
}

void PtxBackend::emitFunction(IRFunction &f, std::ostream &os) {
  PtxEmitter(f, os).run();
}

void PtxBackend::emit(const IRModule &m, std::ostream &os) {
  os << "// Myotis PTX — module: " << m.name() << "\n";
  os << ".version 7.5\n";
  os << ".target sm_70\n";
  os << ".address_size 64\n\n";
  for (auto &fnUp : m.functions()) {
    if (fnUp->isExternal()) continue;
    emitFunction(const_cast<IRFunction &>(*fnUp), os);
    os << "\n";
  }
}

} // namespace

std::unique_ptr<Backend> createPtxBackend() {
  return std::make_unique<PtxBackend>();
}

} // namespace myotis
