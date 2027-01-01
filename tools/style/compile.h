// Turns a MapLibre style into the table src/style_table.h describes. Runs on a PC.
#pragma once

#include <string>
#include <vector>

#include "expr.h"

struct StyleResult {
  std::string file;                          // what goes to /styles/NAME.tms
  std::vector<std::string> notes;            // what the style asks for and will not get
};
// false: not a style, or nothing of it can be drawn
bool compileStyle(const std::string &json, StyleResult *out, std::string *error);
