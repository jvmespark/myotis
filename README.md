# Myotis

A small, complete optimizing compiler for a C-like statically typed language called **Myo**

```
     Myo source
       │
       ▼  hand-written DFA lexer
     Tokens
       │
       ▼  recursive-descent + Pratt parser
       AST
       │
       ▼  IRGen (allocas + loads/stores)
   Linear IR
       │
       ▼  Mem2Reg (iterated dominance frontier → SSA φ)
       │  ConstFold · DCE · SimplifyCFG · GVN · LICM
       │  LoopUnroll · SLP-Vectorize
       ▼
   Optimized SSA IR
       │
       ▼  Linear-scan register allocation + list scheduling
       ▼
   ┌───────────┬───────────┬───────────┐
   │  x86-64   │  ARM64    │   PTX     │
   │ (System V │ (AAPCS64) │ (kernels) │
   │  AVX-512) │           │           │
   └───────────┴───────────┴───────────┘
```

## Quick start

```bash
cmake -S . -B build
cmake --build build -j

# Pretty-print the AST
./build/myotisc --emit=ast examples/fib.myo

# Print the SSA IR after O2
./build/myotisc --emit=ir --opt=2 examples/fib.myo

# Emit x86-64 assembly
./build/myotisc --target=x86 examples/fib.myo > fib.s
as fib.s -o fib.o
```

## Overview

| Stage           | File / directory                          | Notes                                                   |
|-----------------|-------------------------------------------|---------------------------------------------------------|
| Lexer           | `src/lexer/Lexer.cpp`                     | Hand-written DFA, ~30 token kinds                       |
| Parser          | `src/parser/Parser.cpp`                   | Recursive descent + Pratt; error recovery              |
| AST             | `src/ast/AST.cpp`                         | Visitor-friendly, with pretty-printer                  |
| IRGen           | `src/irgen/IRGen.cpp`                     | Allocas + loads/stores, Mem2Reg later                  |
| IR core         | `src/ir/`                                 | Use-list, constant cache, IRBuilder                    |
| Dominance       | `src/analysis/Dominance.cpp`              | Cooper-Harvey-Kennedy iterative                        |
| Loops           | `src/analysis/LoopInfo.cpp`               | Natural-loop discovery via back-edges                  |
| Pass manager    | `src/opt/PassManager.cpp`                 | Function/Module passes; default O0/O1/O2 pipelines     |
| Mem2Reg         | `src/opt/Mem2Reg.cpp`                     | Iterated DF, dominance-tree renaming                   |
| ConstFold       | `src/opt/ConstFold.cpp`                   | Two-constant arith, algebraic identities               |
| DCE             | `src/opt/DCE.cpp`                         | Worklist liveness from side-effecting seeds            |
| SimplifyCFG     | `src/opt/SimplifyCFG.cpp`                 | Unreachable removal, branch folding, block merging     |
| GVN             | `src/opt/GVN.cpp`                         | Hash on canonicalized operands; dom-tree walk          |
| LICM            | `src/opt/LICM.cpp`                        | Hoists pure invariants to a synthesized preheader      |
| LoopUnroll      | `src/opt/LoopUnroll.cpp`                  | Full unroll of small constant-trip loops               |
| SLP-Vectorize   | `src/opt/Vectorize.cpp`                   | Fuses 4/8/16 lock-step scalar ops into `vec.*`         |
| Codegen helpers | `src/codegen/CodegenSupport.cpp`          | Linear scan, list scheduler, parallel copies           |
| x86-64 backend  | `src/codegen/x86/X86Backend.cpp`          | System V; AVX-512 emission for vec ops                 |
| ARM64 backend   | `src/codegen/arm/ArmBackend.cpp`          | AAPCS64                                                 |
| PTX backend     | `src/codegen/ptx/PtxBackend.cpp`          | NVIDIA virtual ISA, `kernel_*` → `.entry`              |

## Driver flags

```
myotisc [OPTIONS] FILE

  --emit=tokens|ast|ir|asm   what to emit (default: asm)
  --target=x86|arm|ptx       backend (default: x86)
  --opt=0|1|2                optimization level (default: 2)
  --no-vec                   disable the vectorizer
  --no-unroll                disable loop unrolling
  -o FILE                    output file (default: stdout)
```

## Build & test

```bash
cmake -S . -B build
cmake --build build -j

# Unit + integration tests
build/tests/test_lexer
build/tests/test_parser
build/tests/test_dominance
build/tests/test_mem2reg
build/tests/test_constfold
build/tests/test_pipeline

# End-to-end execution test
./scripts/run_examples.sh
```