#include "myotis/support/Diagnostic.h"

namespace myotis {

const char *severityName(DiagSeverity s) {
  switch (s) {
  case DiagSeverity::Note:    return "note";
  case DiagSeverity::Warning: return "warning";
  case DiagSeverity::Error:   return "error";
  }
  return "?";
}

} // namespace myotis
