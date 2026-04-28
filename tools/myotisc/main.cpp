// myotisc — Myotis compiler driver
//
// Usage:
//   myotisc [options] input.myo
//
// Options:
//   --emit=tokens|ast|ir|asm    What to emit on stdout (default: asm)
//   --target=x86|arm|ptx        Target architecture (default: x86)
//   --opt=0|1|2                 Optimization level (default: 2)
//   -o <file>                   Write output to <file> instead of stdout
//   --no-vec                    Disable vectorization pass
//   --no-unroll                 Disable loop-unroll pass
//   --help                      Print this message
//
#include "myotis/ast/AST.h"
#include "myotis/codegen/Backend.h"
#include "myotis/ir/IRPrinter.h"
#include "myotis/ir/Module.h"
#include "myotis/irgen/IRGen.h"
#include "myotis/lexer/Lexer.h"
#include "myotis/opt/PassManager.h"
#include "myotis/parser/Parser.h"
#include "myotis/support/Diagnostic.h"
#include "myotis/support/SourceManager.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace myotis;

namespace {

struct Options {
  std::string input;
  std::string output;
  std::string emit = "asm";
  std::string target = "x86";
  int optLevel = 2;
  bool vectorize = true;
  bool unroll = true;
};

void usage(std::ostream &os) {
  os << "Usage: myotisc [options] input.myo\n"
     << "  --emit=tokens|ast|ir|asm   what to emit (default: asm)\n"
     << "  --target=x86|arm|ptx       target arch (default: x86)\n"
     << "  --opt=N                    opt level 0-2 (default 2)\n"
     << "  -o <file>                  output file\n"
     << "  --no-vec                   disable vectorization\n"
     << "  --no-unroll                disable loop unrolling\n"
     << "  --help                     show this help\n";
}

bool parseArgs(int argc, char **argv, Options &opt) {
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--help" || a == "-h") { usage(std::cout); std::exit(0); }
    else if (a.rfind("--emit=", 0) == 0) opt.emit = a.substr(7);
    else if (a.rfind("--target=", 0) == 0) opt.target = a.substr(9);
    else if (a.rfind("--opt=", 0) == 0) opt.optLevel = std::stoi(a.substr(6));
    else if (a == "--no-vec") opt.vectorize = false;
    else if (a == "--no-unroll") opt.unroll = false;
    else if (a == "-o") {
      if (++i >= argc) { std::cerr << "missing arg to -o\n"; return false; }
      opt.output = argv[i];
    }
    else if (a[0] == '-') { std::cerr << "unknown flag: " << a << "\n"; return false; }
    else opt.input = a;
  }
  if (opt.input.empty()) { usage(std::cerr); return false; }
  return true;
}

void emitDiagnostics(const SourceManager &sm, const DiagnosticEngine &de) {
  for (auto &d : de.diagnostics()) {
    std::cerr << sm.filename() << ':' << d.loc << ": "
              << severityName(d.severity) << ": " << d.message << "\n";
    if (d.loc.isValid()) {
      std::string line = sm.getLine(d.loc.line);
      std::cerr << "  " << line << "\n  ";
      for (unsigned i = 1; i < d.loc.column; ++i) std::cerr << ' ';
      std::cerr << "^\n";
    }
  }
}

} // namespace

int main(int argc, char **argv) {
  Options opt;
  if (!parseArgs(argc, argv, opt)) return 1;

  std::ifstream in(opt.input);
  if (!in) { std::cerr << "cannot open " << opt.input << "\n"; return 1; }
  std::ostringstream buf;
  buf << in.rdbuf();
  SourceManager sm(opt.input, buf.str());
  DiagnosticEngine de;

  Lexer lexer(sm.buffer(), de);
  auto tokens = lexer.tokenize();
  if (de.hasErrors()) { emitDiagnostics(sm, de); return 1; }

  if (opt.emit == "tokens") {
    for (auto &t : tokens)
      std::cout << t.loc << '\t' << tokenKindName(t.kind) << '\t' << t.text << "\n";
    return 0;
  }

  Parser parser(std::move(tokens), de);
  auto ast = parser.parseModule(opt.input);
  if (de.hasErrors()) { emitDiagnostics(sm, de); return 1; }

  if (opt.emit == "ast") {
    std::cout << prettyPrint(*ast);
    return 0;
  }

  IRGenerator irgen(de);
  auto mod = irgen.run(*ast);
  if (de.hasErrors()) { emitDiagnostics(sm, de); return 1; }

  // Run the optimization pipeline.
  if (opt.optLevel > 0) {
    auto pm = PassManager::defaultPipeline(opt.optLevel, opt.unroll,
                                           opt.vectorize);
    pm.run(*mod, /*verbose=*/false);
  }

  if (opt.emit == "ir") {
    std::cout << printModule(*mod);
    return 0;
  }

  // Codegen.
  std::unique_ptr<Backend> backend;
  if (opt.target == "x86")      backend = createX86Backend();
  else if (opt.target == "arm") backend = createArmBackend();
  else if (opt.target == "ptx") backend = createPtxBackend();
  else { std::cerr << "unknown target: " << opt.target << "\n"; return 1; }

  std::ostream *out = &std::cout;
  std::ofstream outFile;
  if (!opt.output.empty()) {
    outFile.open(opt.output);
    if (!outFile) {
      std::cerr << "cannot write to " << opt.output << "\n";
      return 1;
    }
    out = &outFile;
  }
  backend->emit(*mod, *out);
  return 0;
}
