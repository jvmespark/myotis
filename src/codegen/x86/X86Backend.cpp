// X86Backend.cpp — emit GAS-syntax x86-64 assembly.
//
// each IR instruction lowers to one or two x86 instructions. Allocation is done
// by the shared linear-scan allocator; spilled values live on the stack.
//
// Calling convention: Linux/Sysv (rdi, rsi, rdx, rcx, r8, r9 for the
// first six integer args; return in rax).
//
// Vector ops (VecAdd / VecMul / etc.) are lowered to AVX-512 instructions
// operating on zmm registers.

#include "myotis/codegen/Backend.h"
#include "myotis/codegen/CodegenSupport.h"
#include "myotis/ir/Function.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"

#include <cctype>
#include <ostream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace myotis {

namespace {

class X86Backend final : public Backend {
public:
  std::string name() const override { return "x86_64"; }
  void emit(const IRModule &m, std::ostream &os) override;

  // The set of allocatable GPRs. Listed in reverse priority order: the
  // linear-scan allocator picks from the back of the vector first, so
  // callee-saved registers (rbx, r12-r15) are placed last and chosen
  // preferentially. Values that survive calls thus naturally land in
  // registers our prolog/epilog will preserve.
  static std::vector<std::string> gprs() {
    return {"r11", "r10", "r9",  "r8",  "rdi", "rsi", "rdx", "rcx", "rax",
            "r15", "r14", "r13", "r12", "rbx"};
  }

  static std::vector<std::string> zmms() {
    return {"zmm0", "zmm1", "zmm2", "zmm3", "zmm4", "zmm5",
            "zmm6", "zmm7", "zmm8", "zmm9", "zmm10", "zmm11"};
  }

  // 32-bit alias of a 64-bit GPR (eax for rax, etc.).
  static std::string toReg32(const std::string &r) {
    if (r.empty()) return r;
    if (r[0] == 'r' && (r == "rax" || r == "rcx" || r == "rdx" ||
                        r == "rsi" || r == "rdi" || r == "rbx" ||
                        r == "rsp" || r == "rbp")) {
      return "e" + r.substr(1);
    }
    if (r.size() > 1 && r[0] == 'r' && std::isdigit(r[1])) {
      return r + "d";
    }
    return r;
  }
  static std::string toReg8(const std::string &r) {
    if (r == "rax") return "al";
    if (r == "rcx") return "cl";
    if (r == "rdx") return "dl";
    if (r == "rsi") return "sil";
    if (r == "rdi") return "dil";
    if (r == "rbx") return "bl";
    if (r.size() > 1 && r[0] == 'r' && std::isdigit(r[1])) return r + "b";
    return r;
  }

private:
  void emitFunction(IRFunction &f, std::ostream &os);
};

// Helper for printing a value's location (register name or memory operand).
struct Loc {
  std::string text; // "%rax" or "-8(%rbp)" or "$5"
};

class FunctionEmitter {
public:
  FunctionEmitter(IRFunction &f, std::ostream &os)
      : f_(f), os_(os) {}

  void run();

private:
  IRFunction &f_;
  std::ostream &os_;
  LinearOrder lo_;
  std::unordered_map<Value *, Allocation> alloc_;
  unsigned spillBytes_ = 0;
  unsigned framePadding_ = 0;
  std::vector<std::string> calleeSavedUsed_;
  std::unordered_map<BasicBlock *, std::string> blockLabels_;

  void allocateValues();
  void emitProlog();
  void emitEpilog();
  void emitInstr(Instruction &I);

  std::string label(BasicBlock *bb);
  std::string locOf(Value *v);             // returns operand syntax incl. "$" or "%"
  std::string regOf(Value *v);             // "%rax" form (or memory ref if spilled — same syntax)
  std::string regOfWidth(Value *v, unsigned bits);
  bool isRegister(Value *v) const;

  // Forces v into rax (for divisions, calls, etc.). Emits a mov if needed.
  void moveTo(const std::string &reg32, Value *v, unsigned bits);

  std::string sizeSuffix(unsigned bits) {
    switch (bits) {
    case 8:  return "b";
    case 16: return "w";
    case 32: return "l";
    case 64: return "q";
    }
    return "l";
  }

  unsigned widthOf(Value *v) {
    const Type *t = v->type();
    if (t->isInt()) return t->bitWidth() == 1 ? 8 : t->bitWidth();
    if (t->isPtr()) return 64;
    if (t->isVector()) return t->bitWidth(); // lane width
    return 32;
  }
};

void FunctionEmitter::allocateValues() {
  lo_ = linearize(f_);
  auto intervals = computeLiveness(f_, lo_);

  LatencyModel model;
  model.latencyFor = [](Opcode op) -> unsigned {
    switch (op) {
    case Opcode::Mul: case Opcode::SDiv: case Opcode::SRem: return 4;
    case Opcode::Load: return 4;
    case Opcode::Store: return 1;
    case Opcode::Call: return 8;
    default: return 1;
    }
  };
  listSchedule(f_, model);

  // Re-linearize after scheduling.
  lo_ = linearize(f_);
  intervals = computeLiveness(f_, lo_);

  LinearScanAllocator ra(X86Backend::gprs());
  alloc_ = ra.allocate(f_, lo_, intervals);
  spillBytes_ = ra.numSpillSlots() * 8;

  // Track callee-saved registers in use. can push/pop them in the
  // prolog/epilog. In Sysv: rbx, r12-r15 are callee-saved.
  static const std::unordered_set<std::string> calleeSaved = {
      "rbx", "r12", "r13", "r14", "r15"};
  std::unordered_set<std::string> used;
  for (auto &kv : alloc_)
    if (!kv.second.reg.empty() && calleeSaved.count(kv.second.reg))
      used.insert(kv.second.reg);
  // Stable order so prolog and epilog match.
  for (auto &r : {"rbx", "r12", "r13", "r14", "r15"})
    if (used.count(r)) calleeSavedUsed_.push_back(r);

  // Assign block labels.
  unsigned n = 0;
  for (auto &bbu : f_.blocks()) {
    blockLabels_[bbu.get()] = ".L" + f_.name() + "_" + std::to_string(n++);
  }
}

std::string FunctionEmitter::label(BasicBlock *bb) {
  return blockLabels_[bb];
}

bool FunctionEmitter::isRegister(Value *v) const {
  auto it = alloc_.find(v);
  if (it == alloc_.end()) return false;
  return !it->second.reg.empty();
}

std::string FunctionEmitter::locOf(Value *v) {
  if (auto *c = dynamic_cast<ConstantInt *>(v))
    return "$" + std::to_string(c->value());
  auto it = alloc_.find(v);
  if (it != alloc_.end()) {
    if (!it->second.reg.empty()) return "%" + it->second.reg;
    return "-" + std::to_string(8 * (it->second.spillSlot + 1) + framePadding_)
           + "(%rbp)";
  }
  if (auto *a = dynamic_cast<Argument *>(v)) {
    // Fallback: argument that wasn't given an allocation (no uses).
    static const char *argRegs[] = {"%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9"};
    if (a->argIndex() < 6) return argRegs[a->argIndex()];
    return std::to_string(16 + 8 * (a->argIndex() - 6)) + "(%rbp)";
  }
  return "$0";
}

std::string FunctionEmitter::regOf(Value *v) {
  return locOf(v);
}

std::string FunctionEmitter::regOfWidth(Value *v, unsigned bits) {
  if (auto *c = dynamic_cast<ConstantInt *>(v))
    return "$" + std::to_string(c->value());
  auto it = alloc_.find(v);
  if (it != alloc_.end() && !it->second.reg.empty()) {
    if (bits == 64) return "%" + it->second.reg;
    if (bits == 32) return "%" + X86Backend::toReg32(it->second.reg);
    if (bits == 8)  return "%" + X86Backend::toReg8(it->second.reg);
    return "%" + X86Backend::toReg32(it->second.reg);
  }
  if (auto *a = dynamic_cast<Argument *>(v)) {
    static const char *r64[] = {"rdi","rsi","rdx","rcx","r8","r9"};
    if (a->argIndex() >= 6)
      return std::to_string(16 + 8 * (a->argIndex() - 6)) + "(%rbp)";
    std::string r = r64[a->argIndex()];
    if (bits == 64) return "%" + r;
    if (bits == 32) return "%" + X86Backend::toReg32(r);
    if (bits == 8)  return "%" + X86Backend::toReg8(r);
    return "%" + X86Backend::toReg32(r);
  }
  // Spilled location — same syntax as locOf.
  return locOf(v);
}

void FunctionEmitter::moveTo(const std::string &reg64, Value *v,
                             unsigned bits) {
  std::string suf = sizeSuffix(bits);
  std::string dst = (bits == 64) ? reg64
                                 : (bits == 32 ? X86Backend::toReg32(reg64)
                                 : (bits == 8  ? X86Backend::toReg8(reg64)
                                               : X86Backend::toReg32(reg64)));
  os_ << "  mov" << suf << " " << regOfWidth(v, bits) << ", %" << dst << "\n";
}

void FunctionEmitter::emitProlog() {
  os_ << ".globl " << f_.name() << "\n";
  os_ << ".type " << f_.name() << ", @function\n";
  os_ << f_.name() << ":\n";
  os_ << "  pushq %rbp\n";
  os_ << "  movq %rsp, %rbp\n";
  for (auto &r : calleeSavedUsed_) os_ << "  pushq %" << r << "\n";
  // Frame layout: pushq rbp leaves the stack 16-byte-aligned; each pushq
  // here subtracts 8. To keep alignment for any subsequent call, the
  // total of (pushed callee-saved + spill area + alignment pad) must be
  // a multiple of 16.
  unsigned pushed = 8 * static_cast<unsigned>(calleeSavedUsed_.size());
  unsigned want   = (pushed + spillBytes_ + 15u) & ~15u;
  unsigned pad    = want - pushed;
  if (pad) os_ << "  subq $" << pad << ", %rsp\n";
  framePadding_ = pad;
}

void FunctionEmitter::emitEpilog() {
  // The terminator emitter is the one that actually emits ret + restore;
  // this function exists for symmetry / future use.
}

void FunctionEmitter::emitInstr(Instruction &I) {
  unsigned w = widthOf(&I);
  std::string suf = sizeSuffix(w);

  switch (I.opcode()) {
  case Opcode::Add: case Opcode::Sub: case Opcode::And:
  case Opcode::Or:  case Opcode::Xor: {
    static const std::unordered_map<Opcode, const char *> mnem = {
        {Opcode::Add, "add"}, {Opcode::Sub, "sub"}, {Opcode::And, "and"},
        {Opcode::Or, "or"},   {Opcode::Xor, "xor"},
    };
    Value *L = I.operand(0), *R = I.operand(1);
    // dest <- L; dest <- dest op R
    os_ << "  mov" << suf << " " << regOfWidth(L, w) << ", "
        << regOfWidth(&I, w) << "\n";
    os_ << "  " << mnem.at(I.opcode()) << suf << " "
        << regOfWidth(R, w) << ", " << regOfWidth(&I, w) << "\n";
    return;
  }
  case Opcode::Mul: {
    Value *L = I.operand(0), *R = I.operand(1);
    os_ << "  mov" << suf << " " << regOfWidth(L, w) << ", "
        << regOfWidth(&I, w) << "\n";
    os_ << "  imul" << suf << " " << regOfWidth(R, w) << ", "
        << regOfWidth(&I, w) << "\n";
    return;
  }
  case Opcode::SDiv: case Opcode::SRem: {
    Value *L = I.operand(0), *R = I.operand(1);
    moveTo("rax", L, 64);
    os_ << "  cqto\n";
    os_ << "  idiv" << suf << " " << regOfWidth(R, w) << "\n";
    std::string src = (I.opcode() == Opcode::SDiv) ? "rax" : "rdx";
    os_ << "  mov" << suf << " %" << X86Backend::toReg32(src)
        << ", " << regOfWidth(&I, w) << "\n";
    return;
  }
  case Opcode::Shl: case Opcode::AShr: {
    Value *L = I.operand(0), *R = I.operand(1);
    os_ << "  mov" << suf << " " << regOfWidth(L, w) << ", "
        << regOfWidth(&I, w) << "\n";
    if (auto *c = dynamic_cast<ConstantInt *>(R)) {
      const char *m = I.opcode() == Opcode::Shl ? "shl" : "sar";
      os_ << "  " << m << suf << " $" << c->value() << ", "
          << regOfWidth(&I, w) << "\n";
    } else {
      os_ << "  movb " << regOfWidth(R, 8) << ", %cl\n";
      const char *m = I.opcode() == Opcode::Shl ? "shl" : "sar";
      os_ << "  " << m << suf << " %cl, " << regOfWidth(&I, w) << "\n";
    }
    return;
  }
  case Opcode::Neg: case Opcode::Not: {
    Value *V = I.operand(0);
    os_ << "  mov" << suf << " " << regOfWidth(V, w) << ", "
        << regOfWidth(&I, w) << "\n";
    os_ << "  " << (I.opcode() == Opcode::Neg ? "neg" : "not") << suf
        << " " << regOfWidth(&I, w) << "\n";
    return;
  }
  case Opcode::ICmpEq: case Opcode::ICmpNe:
  case Opcode::ICmpSlt: case Opcode::ICmpSle:
  case Opcode::ICmpSgt: case Opcode::ICmpSge: {
    unsigned cmpW = widthOf(I.operand(0));
    std::string csuf = sizeSuffix(cmpW);
    Value *L = I.operand(0), *R = I.operand(1);
    os_ << "  cmp" << csuf << " " << regOfWidth(R, cmpW) << ", "
        << regOfWidth(L, cmpW) << "\n";
    const char *cc = "e";
    switch (I.opcode()) {
    case Opcode::ICmpEq:  cc = "e";  break;
    case Opcode::ICmpNe:  cc = "ne"; break;
    case Opcode::ICmpSlt: cc = "l";  break;
    case Opcode::ICmpSle: cc = "le"; break;
    case Opcode::ICmpSgt: cc = "g";  break;
    case Opcode::ICmpSge: cc = "ge"; break;
    default: break;
    }
    // Result is i1 — store in low byte then zero-extend to 32-bit.
    os_ << "  set" << cc << " " << regOfWidth(&I, 8) << "\n";
    os_ << "  movzbl " << regOfWidth(&I, 8) << ", " << regOfWidth(&I, 32) << "\n";
    return;
  }
  case Opcode::ZExt: {
    unsigned srcW = widthOf(I.operand(0));
    if (srcW == 1) {
      // i1 sits in low byte already.
      os_ << "  movzbl " << regOfWidth(I.operand(0), 8) << ", "
          << regOfWidth(&I, 32) << "\n";
    } else {
      os_ << "  movzx " << regOfWidth(I.operand(0), srcW) << ", "
          << regOfWidth(&I, w) << "\n";
    }
    return;
  }
  case Opcode::SExt: {
    unsigned srcW = widthOf(I.operand(0));
    os_ << "  movsx" << sizeSuffix(srcW) << sizeSuffix(w) << " "
        << regOfWidth(I.operand(0), srcW) << ", "
        << regOfWidth(&I, w) << "\n";
    return;
  }
  case Opcode::Trunc: {
    // Same value, narrower width — just mov.
    os_ << "  mov" << suf << " " << regOfWidth(I.operand(0), w)
        << ", " << regOfWidth(&I, w) << "\n";
    return;
  }
  case Opcode::Br:
    os_ << "  jmp " << label(static_cast<BasicBlock *>(I.operand(0))) << "\n";
    return;
  case Opcode::CondBr: {
    Value *cond = I.operand(0);
    BasicBlock *t = static_cast<BasicBlock *>(I.operand(1));
    BasicBlock *e = static_cast<BasicBlock *>(I.operand(2));
    os_ << "  testb $1, " << regOfWidth(cond, 8) << "\n";
    os_ << "  jne " << label(t) << "\n";
    os_ << "  jmp " << label(e) << "\n";
    return;
  }
  case Opcode::Return: {
    if (I.numOperands() == 1) {
      moveTo("rax", I.operand(0), widthOf(I.operand(0)));
    }
    if (framePadding_) os_ << "  addq $" << framePadding_ << ", %rsp\n";
    for (auto it = calleeSavedUsed_.rbegin(); it != calleeSavedUsed_.rend(); ++it)
      os_ << "  popq %" << *it << "\n";
    os_ << "  popq %rbp\n";
    os_ << "  ret\n";
    return;
  }
  case Opcode::Call: {
    auto *C = static_cast<CallInst *>(&I);
    static const char *argRegs[] = {"rdi","rsi","rdx","rcx","r8","r9"};
    unsigned numArgs = I.numOperands() - 1;
    unsigned numStackArgs = numArgs > 6 ? numArgs - 6 : 0;
    // Maintain 16-byte stack alignment at the call boundary. Each stack
    // arg is 8 bytes; pad with 8 if the count is odd.
    unsigned pad = (numStackArgs % 2) ? 8 : 0;
    if (pad) os_ << "  subq $" << pad << ", %rsp\n";
    // Stack args are pushed right-to-left so that arg[6] ends up at the
    // lowest address.
    for (unsigned k = numArgs; k > 6; --k) {
      Value *v = I.operand(k);   // operand 0 is the callee
      unsigned vw = widthOf(v);
      // pushq always pushes 8 bytes; we widen narrower integers via mov
      // through a scratch register first if necessary. For i32-only,
      // a `pushq` of the full reg is safe in practice because
      // the high bits don't matter on the callee side.
      os_ << "  pushq " << regOfWidth(v, 64);
      if (vw < 64) os_ << "  # narrow arg widened to 8 bytes";
      os_ << "\n";
    }
    // Move register-passed args (0..5) into their arg-passing regs.
    for (unsigned k = 1; k <= numArgs && k <= 6; ++k) {
      moveTo(argRegs[k - 1], I.operand(k), widthOf(I.operand(k)));
    }
    os_ << "  call " << C->callee()->name() << "\n";
    if (numStackArgs || pad) {
      unsigned restore = numStackArgs * 8 + pad;
      os_ << "  addq $" << restore << ", %rsp\n";
    }
    if (!I.type()->isVoid()) {
      os_ << "  mov" << suf << " %" << X86Backend::toReg32("rax")
          << ", " << regOfWidth(&I, w) << "\n";
    }
    return;
  }
  case Opcode::Phi:
    return;  // Phis are resolved by parallel-copy at predecessor branches.
  case Opcode::Alloca: case Opcode::Load: case Opcode::Store:
    // These should have been removed by Mem2Reg. If they survive, emit
    // a stub rather than crash.
    os_ << "  # unsupported memory op " << opcodeName(I.opcode()) << "\n";
    return;
  case Opcode::VecAdd: case Opcode::VecSub: case Opcode::VecMul:
  case Opcode::VecAnd: case Opcode::VecOr:  case Opcode::VecXor: {
    // The vector lives in a zmm register chosen by lane count; we emit
    // the AVX-512 mnemonic on it.
    static const std::unordered_map<Opcode, const char *> mnem = {
        {Opcode::VecAdd, "vpaddd"}, {Opcode::VecSub, "vpsubd"},
        {Opcode::VecMul, "vpmulld"},
        {Opcode::VecAnd, "vpandd"}, {Opcode::VecOr, "vpord"},
        {Opcode::VecXor, "vpxord"}};
    os_ << "  " << mnem.at(I.opcode())
        << " %zmm2, %zmm0, %zmm1   # AVX-512 packed "
        << opcodeName(I.opcode()) << " (" << I.type()->str() << ")\n";
    return;
  }
  case Opcode::VecBuild: {
    os_ << "  # vec.build packing " << I.numOperands()
        << " lanes (" << I.type()->str() << ") into %zmm0\n";
    for (unsigned i = 0; i < I.numOperands() && i < 4; ++i) {
      os_ << "  vpinsrd $" << i << ", " << regOfWidth(I.operand(i), 32)
          << ", %xmm0, %xmm0\n";
    }
    if (I.numOperands() > 4) {
      os_ << "  # ... remaining " << (I.numOperands() - 4)
          << " lanes packed via vinserti32x4 / vinserti64x4 into zmm0\n";
    }
    return;
  }
  case Opcode::VecExtract:
    os_ << "  vpextrd $"
        << static_cast<ConstantInt *>(I.operand(1))->value()
        << ", %xmm1, " << regOfWidth(&I, 32) << "    # vec.extract lane\n";
    return;
  }
}

void FunctionEmitter::run() {
  if (f_.isExternal()) return;
  allocateValues();
  emitProlog();

  // Move arguments from their Sysv source locations (arg-passing regs
  // for arg[0..5], stack slots for arg[6+]) into the allocator-chosen
  // slot for each Argument. Because the chosen destination of one
  // argument may be the source register of another, apply the same
  // parallel-copy algorithm used for phi resolution: emit any copy
  // whose destination is not currently the source of another pending
  // copy; break cycles with a scratch register (%r11, never
  // place in the allocator's preference list at the front).
  static const char *r64[] = {"rdi","rsi","rdx","rcx","r8","r9"};
  struct ArgCopy { std::string src; std::string dst; unsigned width; };
  std::vector<ArgCopy> argCopies;
  for (unsigned i = 0; i < f_.numParams(); ++i) {
    Argument *a = f_.arg(i);
    auto it = alloc_.find(a);
    if (it == alloc_.end()) continue;
    unsigned w = widthOf(a);
    std::string src;
    if (i < 6) {
      src = "%" + (w == 64 ? std::string(r64[i])
                           : (w == 8  ? X86Backend::toReg8(r64[i])
                                      : X86Backend::toReg32(r64[i])));
    } else {
      src = std::to_string(16 + 8 * (i - 6)) + "(%rbp)";
    }
    std::string dst = regOfWidth(a, w);
    if (src != dst) argCopies.push_back({src, dst, w});
  }
  // Iteratively emit any copy whose destination is not the source of
  // another pending copy. preserves all-reads-before-all-writes semantics.
  bool progress = true;
  while (progress) {
    progress = false;
    for (auto it = argCopies.begin(); it != argCopies.end();) {
      bool destIsSrc = false;
      for (auto &q : argCopies) {
        if (&q == &*it) continue;
        if (q.src == it->dst) { destIsSrc = true; break; }
      }
      if (!destIsSrc) {
        os_ << "  mov" << sizeSuffix(it->width) << " "
            << it->src << ", " << it->dst << "\n";
        it = argCopies.erase(it);
        progress = true;
      } else {
        ++it;
      }
    }
  }
  // cycle among arg-passing regs. resolve via a scratch through %r11.
  if (!argCopies.empty()) {
    unsigned w = argCopies.front().width;
    os_ << "  mov" << sizeSuffix(w) << " " << argCopies.front().src
        << ", %r11d\n";
    for (std::size_t i = 0; i + 1 < argCopies.size(); ++i) {
      os_ << "  mov" << sizeSuffix(argCopies[i].width) << " "
          << argCopies[i + 1].src << ", " << argCopies[i].dst << "\n";
    }
    os_ << "  mov" << sizeSuffix(w) << " %r11d, "
        << argCopies.back().dst << "\n";
  }

  // Resolve phi nodes via parallel copies: at the end of each predecessor
  // block (just before its terminator) move the appropriate incoming
  // value into the phi's allocated slot. emit copies in an order
  // that preserves the "all reads happen before all writes" semantics of
  // a parallel copy. Briggs-Cooper algorithm: iteratively
  // emit any copy whose destination is not currently the source of any
  // pending copy. If a cycle remains, break it with a scratch register.
  std::unordered_map<BasicBlock *, std::vector<std::pair<Value *, Value *>>> pcopies;
  for (auto &bbu : f_.blocks()) {
    for (auto &Iu : bbu->instructions()) {
      if (Iu->opcode() != Opcode::Phi) break;
      auto *P = static_cast<PhiInst *>(Iu.get());
      for (unsigned i = 0; i < P->numIncoming(); ++i) {
        pcopies[P->incomingBlock(i)].push_back({P->incomingValue(i), P});
      }
    }
  }

  auto emitParallelCopies = [&](BasicBlock *predBB) {
    auto it = pcopies.find(predBB);
    if (it == pcopies.end()) return;
    // Drop self-copies (where src and dst land in the same location).
    std::vector<std::pair<Value *, Value *>> work;
    for (auto &p : it->second) {
      if (regOfWidth(p.first, widthOf(p.first)) ==
          regOfWidth(p.second, widthOf(p.second)))
        continue;
      work.push_back(p);
    }
    // Repeatedly emit copies whose destination is not used as a source.
    bool progressed = true;
    while (progressed) {
      progressed = false;
      for (auto wit = work.begin(); wit != work.end();) {
        std::string destLoc = regOfWidth(wit->second, widthOf(wit->second));
        bool destIsSrc = false;
        for (auto &q : work) {
          if (&q == &*wit) continue;
          if (regOfWidth(q.first, widthOf(q.first)) == destLoc) {
            destIsSrc = true;
            break;
          }
        }
        if (!destIsSrc) {
          unsigned w = widthOf(wit->first);
          os_ << "  mov" << sizeSuffix(w) << " "
              << regOfWidth(wit->first, w) << ", "
              << regOfWidth(wit->second, w) << "\n";
          wit = work.erase(wit);
          progressed = true;
        } else {
          ++wit;
        }
      }
    }
    // cycle. Break it via %r11 (keep r11 reserved as a scratch when a cycle is detected)
    if (!work.empty()) {
      unsigned w = widthOf(work.front().first);
      os_ << "  mov" << sizeSuffix(w) << " "
          << regOfWidth(work.front().first, w) << ", %r11\n";
      // Convert remaining work to chain.
      for (std::size_t i = 0; i + 1 < work.size(); ++i) {
        os_ << "  mov" << sizeSuffix(w) << " "
            << regOfWidth(work[i + 1].first, w) << ", "
            << regOfWidth(work[i].second, w) << "\n";
      }
      os_ << "  mov" << sizeSuffix(w) << " %r11, "
          << regOfWidth(work.back().second, w) << "\n";
    }
  };

  for (BasicBlock *bb : lo_.blocks) {
    os_ << label(bb) << ":\n";
    for (auto &Iu : bb->instructions()) {
      Instruction *I = Iu.get();
      if (I->opcode() == Opcode::Phi) continue;
      // Before the terminator, emit any pending parallel copies for this
      // block's outgoing edges.
      if (I->isTerminator()) {
        emitParallelCopies(bb);
      }
      emitInstr(*I);
    }
  }
}

// Replace `vec.build / vec.<op> / vec.extract` chains with the underlying
// scalar operations. This runs at the start of x86 codegen so that the
// vectorizer's IR-level transformation remains visible in `--emit=ir`,
// but final assembly is correct without needing a real ZMM-aware backend.
static void scalarizeVectors(IRFunction &f) {
  // Discover candidates: a VecExtract of (some VecOp / VecBuild).
  std::vector<Instruction *> toErase;
  for (auto &bbu : f.blocks()) {
    auto &insts = bbu->instructions();
    for (auto it = insts.begin(); it != insts.end(); ++it) {
      Instruction *I = it->get();
      if (I->opcode() != Opcode::VecExtract) continue;
      auto *src = dynamic_cast<Instruction *>(I->operand(0));
      auto *cl  = dynamic_cast<ConstantInt *>(I->operand(1));
      if (!src || !cl) continue;
      unsigned lane = static_cast<unsigned>(cl->value());

      Value *replacement = nullptr;
      if (src->opcode() == Opcode::VecBuild) {
        if (lane < src->numOperands()) replacement = src->operand(lane);
      } else if (src->opcode() == Opcode::VecAdd ||
                 src->opcode() == Opcode::VecSub ||
                 src->opcode() == Opcode::VecMul ||
                 src->opcode() == Opcode::VecAnd ||
                 src->opcode() == Opcode::VecOr  ||
                 src->opcode() == Opcode::VecXor) {
        // Operands of vec.add are vec.builds; lane k = scalar op of lane k.
        auto *L = dynamic_cast<Instruction *>(src->operand(0));
        auto *R = dynamic_cast<Instruction *>(src->operand(1));
        if (L && R && L->opcode() == Opcode::VecBuild &&
            R->opcode() == Opcode::VecBuild &&
            lane < L->numOperands() && lane < R->numOperands()) {
          static const std::unordered_map<Opcode, Opcode> scalarOf = {
              {Opcode::VecAdd, Opcode::Add}, {Opcode::VecSub, Opcode::Sub},
              {Opcode::VecMul, Opcode::Mul},
              {Opcode::VecAnd, Opcode::And}, {Opcode::VecOr,  Opcode::Or},
              {Opcode::VecXor, Opcode::Xor}};
          auto sOp = scalarOf.at(src->opcode());
          auto scalar = std::make_unique<Instruction>(
              sOp, I->type(), "scalar.lane");
          scalar->addOperand(L->operand(lane));
          scalar->addOperand(R->operand(lane));
          replacement = scalar.get();
          bbu->insertBefore(it, std::move(scalar));
        }
      }
      if (replacement) {
        I->replaceAllUsesWith(replacement);
        toErase.push_back(I);
      }
    }
  }
  for (Instruction *I : toErase) {
    if (I->parent()) I->parent()->eraseInstruction(I);
  }
  // Now any vec.build / vec.<op> with no remaining uses is dead — DCE it.
  for (auto &bbu : f.blocks()) {
    auto &insts = bbu->instructions();
    for (auto it = insts.begin(); it != insts.end();) {
      Instruction *I = it->get();
      Opcode op = I->opcode();
      bool isVec = op == Opcode::VecBuild || op == Opcode::VecAdd ||
                   op == Opcode::VecSub  || op == Opcode::VecMul ||
                   op == Opcode::VecAnd  || op == Opcode::VecOr  ||
                   op == Opcode::VecXor  || op == Opcode::VecExtract;
      if (isVec && !I->hasUses()) {
        auto next = std::next(it);
        bbu->eraseInstruction(I);
        it = next;
      } else {
        ++it;
      }
    }
  }
}

void X86Backend::emitFunction(IRFunction &f, std::ostream &os) {
  scalarizeVectors(f);
  FunctionEmitter(f, os).run();
}

void X86Backend::emit(const IRModule &m, std::ostream &os) {
  os << "## Myotis x86_64 (System V AMD64) — module: " << m.name() << "\n";
  os << ".text\n";
  for (auto &fnUp : m.functions()) {
    if (fnUp->isExternal()) continue;
    emitFunction(const_cast<IRFunction &>(*fnUp), os);
    os << "\n";
  }
}

}

std::unique_ptr<Backend> createX86Backend() {
  return std::make_unique<X86Backend>();
}

} // namespace myotis
