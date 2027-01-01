// Just enough JSON to read a style. Objects keep the order of their members.
#pragma once

#include <string>
#include <utility>
#include <vector>

struct Json {
  enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
  double num = 0;                            // also 0 or 1 for Bool
  std::string str;
  std::vector<Json> arr;
  std::vector<std::pair<std::string, Json>> obj;

  bool is(Type t) const { return type == t; }
  const Json *find(const char *key) const;   // nullptr: not there, or not an object
  // false: not JSON. `error` says where
  static bool parse(const std::string &text, Json *out, std::string *error);
};
