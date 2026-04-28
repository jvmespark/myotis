// myotis/support/SourceManager.h
#pragma once

#include "myotis/support/SourceLocation.h"

#include <string>

namespace myotis {

// Owns the textual source for a single translation unit and provides
// utilities for extracting line text from source locations.
class SourceManager {
public:
  SourceManager(std::string filename, std::string buffer)
      : filename_(std::move(filename)), buffer_(std::move(buffer)) {}

  const std::string &filename() const { return filename_; }
  const std::string &buffer() const { return buffer_; }

  // Return the textual contents of the given 1-based line, without the
  // trailing newline. Returns "" if out of range.
  std::string getLine(unsigned line) const;

private:
  std::string filename_;
  std::string buffer_;
};

} // namespace myotis
