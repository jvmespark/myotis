#include "myotis/opt/PassManager.h"

#include <iostream>

namespace myotis {

bool PassManager::run(IRModule &m, bool verbose) {
  bool anyChange = false;
  for (auto &fnUp : m.functions()) {
    if (fnUp->isExternal()) continue;
    for (auto &p : passes_) {
      bool changed = p->run(*fnUp);
      anyChange |= changed;
      if (verbose)
        std::cerr << "[opt] " << p->name() << " on @" << fnUp->name()
                  << (changed ? " (changed)" : " (no-op)") << "\n";
    }
  }
  return anyChange;
}

PassManager PassManager::defaultPipeline(int optLevel, bool enableUnroll,
                                         bool enableVectorize) {
  PassManager pm;
  if (optLevel <= 0) return pm;

  pm.addPass(createMem2RegPass());
  pm.addPass(createSimplifyCFGPass());
  pm.addPass(createConstFoldPass());
  pm.addPass(createDCEPass());

  if (optLevel >= 2) {
    pm.addPass(createGVNPass());
    pm.addPass(createLICMPass());
    if (enableUnroll)    pm.addPass(createLoopUnrollPass());
    if (enableVectorize) pm.addPass(createVectorizePass());
    pm.addPass(createConstFoldPass());
    pm.addPass(createDCEPass());
    pm.addPass(createSimplifyCFGPass());
  }
  return pm;
}

} // namespace myotis
