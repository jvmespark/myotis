// myotis/ir/IRPrinter.h
#pragma once

#include "myotis/ir/Module.h"

#include <ostream>
#include <string>

namespace myotis {

std::string printModule(const IRModule &m);
void printModule(std::ostream &os, const IRModule &m);
void printFunction(std::ostream &os, const IRFunction &f);

} // namespace myotis
