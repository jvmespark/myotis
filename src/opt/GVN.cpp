// GVN.cpp — Global Value Numbering.
//
// A simplified GVN that recognizes "the same pure expression evaluated more
// than once on the same dominator path" and replaces the later occurrences
// with the earlier one.
//
// build a hash table keyed on (opcode, type, canonicalized operand IDs)
// and walk the dominator tree depth-first. Entries are scoped: when 
// leaving a subtree: pop expressions added in that subtree.
// only replace I2 with I1 when I1 dominates I2.
//
// Only pure ops are numbered: the binary arithmetic / bitwise / compare /
// unary / cast set. Loads, stores, calls, allocas, terminators are skipped.

#include "myotis/analysis/Dominance.h"
#include "myotis/ir/Function.h"
#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"
#include "myotis/opt/PassManager.h"

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace myotis {

namespace {

class GVNPass final : public FunctionPass {
public:
  std::string name() const override { return "gvn"; }
  bool run(IRFunction &f) override;

private:
  struct Key {
    int op;
    const Type *ty;
    std::uintptr_t a;
    std::uintptr_t b;
    bool operator==(const Key &o) const {
      return op == o.op && ty == o.ty && a == o.a && b == o.b;
    }
  };
  struct KeyHash {
    std::size_t operator()(const Key &k) const noexcept {
      std::size_t h = std::hash<int>()(k.op);
      h ^= std::hash<const Type *>()(k.ty) + 0x9e3779b9 + (h<<6) + (h>>2);
      h ^= std::hash<std::uintptr_t>()(k.a) + 0x9e3779b9 + (h<<6) + (h>>2);
      h ^= std::hash<std::uintptr_t>()(k.b) + 0x9e3779b9 + (h<<6) + (h>>2);
      return h;
    }
  };

  bool isPure(Instruction *I) {
    Opcode op = I->opcode();
    if (opcodeIsBinaryArith(op) || opcodeIsCompare(op))
      return I->numOperands() == 2;
    if (op == Opcode::Neg || op == Opcode::Not ||
        op == Opcode::ZExt || op == Opcode::SExt || op == Opcode::Trunc)
      return I->numOperands() == 1;
    return false;
  }

  Key keyOf(Instruction *I) {
    Key k;
    k.op = static_cast<int>(I->opcode());
    k.ty = I->type();
    Value *a = I->operand(0);
    Value *b = I->numOperands() > 1 ? I->operand(1) : nullptr;
    // Canonicalize for commutative ops by ordering pointer values.
    if (b && opcodeIsCommutative(I->opcode()) &&
        std::uintptr_t(a) > std::uintptr_t(b))
      std::swap(a, b);
    k.a = reinterpret_cast<std::uintptr_t>(a);
    k.b = reinterpret_cast<std::uintptr_t>(b);
    return k;
  }

  void process(BasicBlock *bb, const DominatorTree &dt,
               std::unordered_map<Key, Instruction *, KeyHash> &table,
               bool &changed);
};

void GVNPass::process(BasicBlock *bb, const DominatorTree &dt,
                     std::unordered_map<Key, Instruction *, KeyHash> &table,
                     bool &changed) {
  // Stack of insertions made in this block to roll back on the way out.
  std::vector<Key> insertedHere;

  auto &insts = bb->instructions();
  for (auto it = insts.begin(); it != insts.end();) {
    Instruction *I = it->get();
    if (!isPure(I)) { ++it; continue; }

    Key k = keyOf(I);
    auto found = table.find(k);
    if (found != table.end() && found->second != I) {
      // Replace I with the dominating equivalent.
      I->replaceAllUsesWith(found->second);
      auto next = std::next(it);
      bb->eraseInstruction(I);
      it = next;
      changed = true;
      continue;
    }
    table[k] = I;
    insertedHere.push_back(k);
    ++it;
  }

  for (BasicBlock *child : dt.domChildren(bb))
    process(child, dt, table, changed);

  // Pop insertions.
  for (auto &k : insertedHere) table.erase(k);
}

bool GVNPass::run(IRFunction &f) {
  if (!f.entry()) return false;
  DominatorTree dt; dt.compute(f);
  std::unordered_map<Key, Instruction *, KeyHash> table;
  bool changed = false;
  process(f.entry(), dt, table, changed);
  return changed;
}

}

std::unique_ptr<FunctionPass> createGVNPass() {
  return std::make_unique<GVNPass>();
}

} // namespace myotis
