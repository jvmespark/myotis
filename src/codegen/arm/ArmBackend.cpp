// ArmBackend.cpp — emit AArch64 assembly (GAS syntax).
//
// Uses the same shared linear-scan allocator and list scheduler as x86,
// parameterized over a different physical-register set and ABI.
//
// Calling convention: AAPCS64 — first 8 integer args in x0..x7, return
// in x0.

#include "myotis/codegen/Backend.h"
#include "myotis/codegen/CodegenSupport.h"
#include "myotis/ir/Function.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"

#include <ostream>
#include <unordered_map>

namespace myotis {

namespace {

class ArmBackend final : public Backend {
public:
  std::string name() const override { return "aarch64"; }
  void emit(const IRModule &m, std::ostream &os) override;

  static std::vector<std::string> gprs() {
    // x9..x15 are caller-saved temporaries; x19..x28 are callee-saved.
    return {"x9","x10","x11","x12","x13","x14","x15",
            "x19","x20","x21","x22","x23","x24","x25"};
  }

private:
  void emitFunction(IRFunction &f, std::ostream &os);
};

class ArmEmitter {
public:
  ArmEmitter(IRFunction &f, std::ostream &os) : f_(f), os_(os) {}
  void run();

private:
  IRFunction &f_;
  std::ostream &os_;
  LinearOrder lo_;
  std::unordered_map<Value *, Allocation> alloc_;
  unsigned spillBytes_ = 0;
  std::unordered_map<BasicBlock *, std::string> labels_;

  std::string label(BasicBlock *bb) { return labels_[bb]; }

  unsigned width(Value *v) {
    const Type *t = v->type();
    if (t->isInt()) return t->bitWidth() == 1 ? 32 : t->bitWidth();
    if (t->isPtr()) return 64;
    return 32;
  }
  std::string regName(Value *v, unsigned w);
  std::string operandStr(Value *v, unsigned w);
};

std::string ArmEmitter::regName(Value *v, unsigned w) {
  // Returns the typed name of v's allocation (xN, wN, immediate, or
  // memory). For arguments, x0..x7.
  if (auto *c = dynamic_cast<ConstantInt *>(v))
    return "#" + std::to_string(c->value());
  if (auto *a = dynamic_cast<Argument *>(v)) {
    if (a->argIndex() < 8) {
      char prefix = (w == 64) ? 'x' : 'w';
      return std::string(1, prefix) + std::to_string(a->argIndex());
    }
    // Spilled arg.
    return std::to_string(8 * (a->argIndex() - 8)) + "(sp)";
  }
  auto it = alloc_.find(v);
  if (it == alloc_.end()) return "wzr";
  if (!it->second.reg.empty()) {
    std::string r = it->second.reg;
    if (w == 32) r[0] = 'w';
    return r;
  }
  return "[sp, #" + std::to_string(8 * (it->second.spillSlot + 1)) + "]";
}

std::string ArmEmitter::operandStr(Value *v, unsigned w) {
  return regName(v, w);
}

void ArmEmitter::run() {
  if (f_.isExternal()) return;

  lo_ = linearize(f_);
  auto intervals = computeLiveness(f_, lo_);
  LatencyModel model;
  model.latencyFor = [](Opcode op) -> unsigned {
    switch (op) {
    case Opcode::Mul: return 3;
    case Opcode::SDiv: case Opcode::SRem: return 8;
    case Opcode::Load: return 4;
    case Opcode::Call: return 8;
    default: return 1;
    }
  };
  listSchedule(f_, model);
  lo_ = linearize(f_);
  intervals = computeLiveness(f_, lo_);
  LinearScanAllocator ra(ArmBackend::gprs());
  alloc_ = ra.allocate(f_, lo_, intervals);
  spillBytes_ = ra.numSpillSlots() * 8;

  unsigned n = 0;
  for (auto &bbu : f_.blocks()) {
    labels_[bbu.get()] = ".L" + f_.name() + "_" + std::to_string(n++);
  }

  os_ << ".globl " << f_.name() << "\n";
  os_ << ".type " << f_.name() << ", %function\n";
  os_ << f_.name() << ":\n";
  unsigned frame = (spillBytes_ + 31u) & ~15u;
  if (!frame) frame = 16;
  os_ << "  stp x29, x30, [sp, #-" << frame << "]!\n";
  os_ << "  mov x29, sp\n";

  // Phi parallel copies, resolved with Briggs-Cooper-style ordering.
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
    std::vector<std::pair<Value *, Value *>> work;
    for (auto &p : it->second) {
      if (regName(p.first, width(p.first)) ==
          regName(p.second, width(p.second)))
        continue;
      work.push_back(p);
    }
    bool progressed = true;
    while (progressed) {
      progressed = false;
      for (auto wit = work.begin(); wit != work.end();) {
        std::string dst = regName(wit->second, width(wit->second));
        bool destIsSrc = false;
        for (auto &q : work) {
          if (&q == &*wit) continue;
          if (regName(q.first, width(q.first)) == dst) {
            destIsSrc = true; break;
          }
        }
        if (!destIsSrc) {
          unsigned w = width(wit->first);
          os_ << "  mov " << regName(wit->second, w) << ", "
              << regName(wit->first, w) << "\n";
          wit = work.erase(wit);
          progressed = true;
        } else {
          ++wit;
        }
      }
    }
    if (!work.empty()) {
      unsigned w = width(work.front().first);
      os_ << "  mov " << (w == 64 ? "x16" : "w16") << ", "
          << regName(work.front().first, w) << "\n";
      for (std::size_t i = 0; i + 1 < work.size(); ++i) {
        os_ << "  mov " << regName(work[i].second, w) << ", "
            << regName(work[i + 1].first, w) << "\n";
      }
      os_ << "  mov " << regName(work.back().second, w) << ", "
          << (w == 64 ? "x16" : "w16") << "\n";
    }
  };

  auto emitArith = [&](const Instruction &I, const char *m) {
    unsigned w = width(const_cast<Instruction *>(&I));
    Value *L = const_cast<Instruction &>(I).operand(0);
    Value *R = const_cast<Instruction &>(I).operand(1);
    os_ << "  " << m << " " << regName(const_cast<Instruction *>(&I), w)
        << ", " << regName(L, w) << ", " << regName(R, w) << "\n";
  };

  for (BasicBlock *bb : lo_.blocks) {
    os_ << label(bb) << ":\n";
    for (auto &Iu : bb->instructions()) {
      Instruction *I = Iu.get();
      if (I->opcode() == Opcode::Phi) continue;
      if (I->isTerminator()) {
        emitParallelCopies(bb);
      }
      switch (I->opcode()) {
      case Opcode::Add: emitArith(*I, "add"); break;
      case Opcode::Sub: emitArith(*I, "sub"); break;
      case Opcode::Mul: emitArith(*I, "mul"); break;
      case Opcode::SDiv: emitArith(*I, "sdiv"); break;
      case Opcode::And: emitArith(*I, "and"); break;
      case Opcode::Or:  emitArith(*I, "orr"); break;
      case Opcode::Xor: emitArith(*I, "eor"); break;
      case Opcode::Shl: emitArith(*I, "lsl"); break;
      case Opcode::AShr: emitArith(*I, "asr"); break;
      case Opcode::Neg: {
        unsigned w = width(I);
        os_ << "  neg " << regName(I, w) << ", " << regName(I->operand(0), w) << "\n";
        break;
      }
      case Opcode::Not: {
        unsigned w = width(I);
        os_ << "  mvn " << regName(I, w) << ", " << regName(I->operand(0), w) << "\n";
        break;
      }
      case Opcode::ICmpEq: case Opcode::ICmpNe: case Opcode::ICmpSlt:
      case Opcode::ICmpSle: case Opcode::ICmpSgt: case Opcode::ICmpSge: {
        unsigned w = width(I->operand(0));
        os_ << "  cmp " << regName(I->operand(0), w) << ", "
            << regName(I->operand(1), w) << "\n";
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
        os_ << "  cset " << regName(I, 32) << ", " << cc << "\n";
        break;
      }
      case Opcode::ZExt: case Opcode::SExt: case Opcode::Trunc:
        os_ << "  mov " << regName(I, width(I)) << ", "
            << regName(I->operand(0), width(I->operand(0))) << "\n";
        break;
      case Opcode::Br:
        os_ << "  b " << label(static_cast<BasicBlock *>(I->operand(0))) << "\n";
        break;
      case Opcode::CondBr: {
        Value *cond = I->operand(0);
        BasicBlock *t = static_cast<BasicBlock *>(I->operand(1));
        BasicBlock *e = static_cast<BasicBlock *>(I->operand(2));
        os_ << "  cbnz " << regName(cond, 32) << ", " << label(t) << "\n";
        os_ << "  b " << label(e) << "\n";
        break;
      }
      case Opcode::Return: {
        if (I->numOperands() == 1) {
          unsigned w = width(I->operand(0));
          os_ << "  mov " << (w == 64 ? "x0" : "w0") << ", "
              << regName(I->operand(0), w) << "\n";
        }
        os_ << "  ldp x29, x30, [sp], #" << frame << "\n";
        os_ << "  ret\n";
        break;
      }
      case Opcode::Call: {
        auto *C = static_cast<CallInst *>(I);
        for (unsigned k = 1; k < I->numOperands(); ++k) {
          if (k - 1 < 8) {
            unsigned w = width(I->operand(k));
            os_ << "  mov " << (w == 64 ? "x" : "w") << (k - 1) << ", "
                << regName(I->operand(k), w) << "\n";
          }
        }
        os_ << "  bl " << C->callee()->name() << "\n";
        if (!I->type()->isVoid()) {
          unsigned w = width(I);
          os_ << "  mov " << regName(I, w) << ", "
              << (w == 64 ? "x0" : "w0") << "\n";
        }
        break;
      }
      default:
        os_ << "  // unsupported on aarch64: " << opcodeName(I->opcode()) << "\n";
        break;
      }
    }
  }
}

// Scalarize VecBuild / VecExtract / VecAdd-style ops back to their lane
// equivalents. The vectorized IR stays visible via `--emit=ir`, but ARM
// final assembly is correct without needing NEON instruction selection.
static void scalarizeVectorsArm(IRFunction &f) {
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
          auto scalar = std::make_unique<Instruction>(
              scalarOf.at(src->opcode()), I->type(), "scalar.lane");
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
  for (Instruction *I : toErase)
    if (I->parent()) I->parent()->eraseInstruction(I);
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

void ArmBackend::emitFunction(IRFunction &f, std::ostream &os) {
  scalarizeVectorsArm(f);
  ArmEmitter(f, os).run();
}

void ArmBackend::emit(const IRModule &m, std::ostream &os) {
  os << "// Myotis aarch64 (AAPCS64) — module: " << m.name() << "\n";
  os << ".text\n";
  for (auto &fnUp : m.functions()) {
    if (fnUp->isExternal()) continue;
    emitFunction(const_cast<IRFunction &>(*fnUp), os);
    os << "\n";
  }
}

} // namespace

std::unique_ptr<Backend> createArmBackend() {
  return std::make_unique<ArmBackend>();
}

} // namespace myotis
