#include "myotis/support/SourceManager.h"

namespace myotis {

std::string SourceManager::getLine(unsigned line) const {
  if (line == 0) return {};
  unsigned current = 1;
  std::size_t i = 0;
  while (i < buffer_.size() && current < line) {
    if (buffer_[i++] == '\n') ++current;
  }
  if (current != line) return {};
  std::size_t start = i;
  while (i < buffer_.size() && buffer_[i] != '\n') ++i;
  return buffer_.substr(start, i - start);
}

} // namespace myotis
