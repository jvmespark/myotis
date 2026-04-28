// myotis/support/Diagnostic.h
#pragma once

#include "myotis/support/SourceLocation.h"

#include <string>
#include <vector>

namespace myotis {

enum class DiagSeverity { Note, Warning, Error };

struct Diagnostic {
  DiagSeverity severity;
  SourceLocation loc;
  std::string message;
};

class DiagnosticEngine {
public:
  void report(DiagSeverity sev, SourceLocation loc, std::string msg) {
    diags_.push_back(Diagnostic{sev, loc, std::move(msg)});
    if (sev == DiagSeverity::Error)
      ++errorCount_;
  }

  void error(SourceLocation loc, std::string msg) {
    report(DiagSeverity::Error, loc, std::move(msg));
  }

  void warning(SourceLocation loc, std::string msg) {
    report(DiagSeverity::Warning, loc, std::move(msg));
  }

  void note(SourceLocation loc, std::string msg) {
    report(DiagSeverity::Note, loc, std::move(msg));
  }

  bool hasErrors() const { return errorCount_ > 0; }
  unsigned errorCount() const { return errorCount_; }
  const std::vector<Diagnostic> &diagnostics() const { return diags_; }

  void clear() {
    diags_.clear();
    errorCount_ = 0;
  }

private:
  std::vector<Diagnostic> diags_;
  unsigned errorCount_ = 0;
};

const char *severityName(DiagSeverity s);

} // namespace myotis
