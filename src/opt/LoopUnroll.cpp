// LoopUnroll.cpp — fully unroll loops with a small, statically known trip count.
//
// canonical post-Mem2Reg loop shape:
//
//   header:
//     %i = phi [ <init>, preheader ], [ <next>, latch ]
//     %c = icmp <pred> %i, <bound>
//     br i1 %c, body, exit
//
// where <init>, <bound> are ConstantInts and the latch contains a single
// instruction `%next = add %i, <step>` (also constant). If the trip count
// is below the threshold and the loop has exactly one latch (= body) and
// one exit, replace the loop with a straight-line copy of its body.
//

#include "myotis/analysis/Dominance.h"
#include "myotis/analysis/LoopInfo.h"
#include "myotis/ir/Function.h"
#include "myotis/ir/IRBuilder.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"
#include "myotis/opt/PassManager.h"

#include <unordered_map>

namespace myotis {

namespace {

class LoopUnrollPass final : public FunctionPass {
public:
  explicit LoopUnrollPass(unsigned threshold) : threshold_(threshold) {}
  std::string name() const override { return "loop-unroll"; }
  bool run(IRFunction &f) override;

private:
  unsigned threshold_;

  bool unrollOne(IRFunction &f, Loop &L);

  // Attempt to read out (init, bound, step, predicate) from a loop
  // matching the canonical pattern. Returns true on success.
  bool matchSimpleLoop(Loop &L, std::int64_t &init, std::int64_t &bound,
                       std::int64_t &step, Opcode &pred,
                       PhiInst *&iv, Instruction *&cmp,
                       Instruction *&next);

  std::int64_t computeTripCount(std::int64_t init, std::int64_t bound,
                                 std::int64_t step, Opcode pred,
                                 bool &valid);
};

bool LoopUnrollPass::matchSimpleLoop(Loop &L, std::int64_t &init,
                                     std::int64_t &bound, std::int64_t &step,
                                     Opcode &pred, PhiInst *&iv,
                                     Instruction *&cmp, Instruction *&next) {
  // Single-latch.
  if (L.latches.size() != 1) return false;
  // Exactly one phi at the header.
  PhiInst *thePhi = nullptr;
  for (auto &Iu : L.header->instructions()) {
    if (Iu->opcode() != Opcode::Phi) break;
    if (thePhi) return false; // more than one phi
    thePhi = static_cast<PhiInst *>(Iu.get());
  }
  if (!thePhi || thePhi->numIncoming() != 2) return false;

  // Identify init (from outside) and next (from latch).
  Value *initVal = nullptr, *nextVal = nullptr;
  BasicBlock *latch = L.latches[0];
  for (unsigned i = 0; i < thePhi->numIncoming(); ++i) {
    if (L.contains(thePhi->incomingBlock(i))) nextVal = thePhi->incomingValue(i);
    else initVal = thePhi->incomingValue(i);
  }
  if (!initVal || !nextVal) return false;

  auto *cInit = dynamic_cast<ConstantInt *>(initVal);
  if (!cInit) return false;
  init = cInit->value();

  // `nextVal` must be an add %iv, <const>.
  auto *nextI = dynamic_cast<Instruction *>(nextVal);
  if (!nextI || nextI->opcode() != Opcode::Add) return false;
  if (nextI->numOperands() != 2) return false;
  Value *o0 = nextI->operand(0), *o1 = nextI->operand(1);
  if (o0 == thePhi) {
    auto *cs = dynamic_cast<ConstantInt *>(o1);
    if (!cs) return false;
    step = cs->value();
  } else if (o1 == thePhi) {
    auto *cs = dynamic_cast<ConstantInt *>(o0);
    if (!cs) return false;
    step = cs->value();
  } else return false;

  // Header terminator must be CondBr on icmp <iv,const>.
  Instruction *T = L.header->terminator();
  if (!T || T->opcode() != Opcode::CondBr) return false;
  auto *cond = dynamic_cast<Instruction *>(T->operand(0));
  if (!cond || !opcodeIsCompare(cond->opcode())) return false;
  Value *l = cond->operand(0), *r = cond->operand(1);
  if (l == thePhi) {
    auto *cb = dynamic_cast<ConstantInt *>(r); if (!cb) return false;
    bound = cb->value(); pred = cond->opcode();
  } else if (r == thePhi) {
    auto *cb = dynamic_cast<ConstantInt *>(l); if (!cb) return false;
    bound = cb->value();
    // swap predicate: a <pred> b == b <flipped> a
    switch (cond->opcode()) {
    case Opcode::ICmpSlt: pred = Opcode::ICmpSgt; break;
    case Opcode::ICmpSle: pred = Opcode::ICmpSge; break;
    case Opcode::ICmpSgt: pred = Opcode::ICmpSlt; break;
    case Opcode::ICmpSge: pred = Opcode::ICmpSle; break;
    default: pred = cond->opcode(); break;
    }
  } else return false;

  // Latch must terminate with Br to header.
  Instruction *LT = latch->terminator();
  if (!LT || LT->opcode() != Opcode::Br) return false;
  if (static_cast<BasicBlock *>(LT->operand(0)) != L.header) return false;

  iv = thePhi;
  cmp = cond;
  next = nextI;
  return true;
}

std::int64_t LoopUnrollPass::computeTripCount(std::int64_t init,
                                              std::int64_t bound,
                                              std::int64_t step, Opcode pred,
                                              bool &valid) {
  valid = false;
  if (step == 0) return 0;
  std::int64_t trip = 0;
  std::int64_t i = init;
  // Bound the iteration to keep this safe for adversarial inputs.
  for (std::int64_t guard = 0; guard < 1000000; ++guard) {
    bool keep;
    switch (pred) {
    case Opcode::ICmpSlt: keep = i <  bound; break;
    case Opcode::ICmpSle: keep = i <= bound; break;
    case Opcode::ICmpSgt: keep = i >  bound; break;
    case Opcode::ICmpSge: keep = i >= bound; break;
    case Opcode::ICmpEq:  keep = i == bound; break;
    case Opcode::ICmpNe:  keep = i != bound; break;
    default: return 0;
    }
    if (!keep) { valid = true; return trip; }
    ++trip;
    i += step;
  }
  return 0;
}

bool LoopUnrollPass::unrollOne(IRFunction &f, Loop &L) {
  std::int64_t init, bound, step;
  Opcode pred;
  PhiInst *iv;
  Instruction *cmp, *next;
  if (!matchSimpleLoop(L, init, bound, step, pred, iv, cmp, next))
    return false;

  // Loop must have exactly two body blocks: header and latch (which equals
  // body). To keep the rewriter simple we require header == latch.
  BasicBlock *latch = L.latches[0];
  if (latch != L.header) return false;
  if (L.blocks.size() != 1) return false;
  if (L.exits.size() != 1) return false;
  BasicBlock *exit = L.exits[0];

  bool ok;
  std::int64_t trip = computeTripCount(init, bound, step, pred, ok);
  if (!ok) return false;

  // Each iteration produces one copy of the header's instructions
  // (excluding phi and terminator).
  unsigned bodyInsts = 0;
  for (auto &Iu : L.header->instructions()) {
    if (Iu->opcode() == Opcode::Phi) continue;
    if (Iu.get() == cmp || Iu->isTerminator()) continue;
    ++bodyInsts;
  }
  if (bodyInsts * trip > threshold_) return false;

  // Find the preheader: the unique outside predecessor of the header.
  BasicBlock *preheader = nullptr;
  for (BasicBlock *p : L.header->predecessors()) {
    if (!L.contains(p)) {
      if (preheader) return false; // multiple outside preds
      preheader = p;
    }
  }
  if (!preheader) return false;

  // The single phi has two incoming. Replace the in-loop incoming with
  // the constant from `init` for the first iteration, then keep cloning
  // the body N times, threading the next value through.
  IRModule *mod = f.module();

  // Determine the IV's type & current value through iterations.
  const Type *ivTy = iv->type();
  Value *currentIV = mod->getConstantInt(ivTy, init);

  // Replace IV phi uses with currentIV for iteration 0 by mapping uses.
  // splice unrolled bodies *before* the original header, then
  // rewrite the preheader's terminator to skip directly to the exit (or
  // a chain of unrolled blocks).
  std::vector<BasicBlock *> chain;
  for (std::int64_t it = 0; it < trip; ++it) {
    BasicBlock *iter = f.insertBlockBefore(L.header,
                                           "unroll.it" + std::to_string(it));
    chain.push_back(iter);

    // Clone non-phi, non-terminator, non-cmp instructions.
    std::unordered_map<Value *, Value *> map;
    map[iv] = currentIV;
    map[cmp] = nullptr;
    map[next] = nullptr;
    for (auto &Iu : L.header->instructions()) {
      Instruction *src = Iu.get();
      if (src->opcode() == Opcode::Phi) continue;
      if (src == cmp || src == next || src->isTerminator()) continue;
      auto cloned = std::make_unique<Instruction>(src->opcode(), src->type(),
                                                  src->name());
      Instruction *raw = cloned.get();
      iter->append(std::move(cloned));
      for (unsigned k = 0; k < src->numOperands(); ++k) {
        Value *o = src->operand(k);
        auto mit = map.find(o);
        raw->addOperand(mit != map.end() && mit->second ? mit->second : o);
      }
      map[src] = raw;
    }
    // Update currentIV for next iter.
    currentIV = mod->getConstantInt(ivTy, init + step * (it + 1));
    // Add a terminator (br to next block, fixed up below).
    auto br = std::make_unique<Instruction>(Opcode::Br, Type::getVoidTy());
    br->addOperand(static_cast<BasicBlock *>(L.header)); // placeholder
    iter->append(std::move(br));
  }
  // Wire up the chain: each iter -> next iter, last iter -> exit.
  for (std::size_t i = 0; i < chain.size(); ++i) {
    BasicBlock *target = (i + 1 < chain.size()) ? chain[i + 1] : exit;
    Instruction *T = chain[i]->terminator();
    T->setOperand(0, target);
  }
  // Rewrite preheader: branch to chain[0] (or exit if trip == 0).
  Instruction *preTerm = preheader->terminator();
  for (unsigned i = 0; i < preTerm->numOperands(); ++i) {
    if (preTerm->operand(i) == L.header)
      preTerm->setOperand(i, chain.empty() ? exit : chain[0]);
  }
  // Phi-fix: in `exit`, any phi that took an incoming from L.header
  // now gets it from chain.back() (or directly from preheader if trip==0).
  BasicBlock *fromBB = chain.empty() ? preheader : chain.back();
  for (auto &Iu : exit->instructions()) {
    if (Iu->opcode() != Opcode::Phi) break;
    auto *P = static_cast<PhiInst *>(Iu.get());
    for (unsigned i = 0; i < P->numIncoming(); ++i) {
      if (P->incomingBlock(i) == L.header) P->setIncomingBlock(i, fromBB);
    }
  }
  // Erase the original loop header (which is now unreachable).
  f.eraseBlock(L.header);

  return true;
}

bool LoopUnrollPass::run(IRFunction &f) {
  if (!f.entry()) return false;
  DominatorTree dt; dt.compute(f);
  LoopInfo li; li.compute(f, dt);
  bool changed = false;
  // Process innermost first by working from highest block-count down.
  std::vector<Loop> loops = li.loops();
  for (auto &L : loops) changed |= unrollOne(f, L);
  return changed;
}

}

std::unique_ptr<FunctionPass> createLoopUnrollPass(unsigned threshold) {
  return std::make_unique<LoopUnrollPass>(threshold);
}

} // namespace myotis
