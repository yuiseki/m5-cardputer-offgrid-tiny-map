// make-style STYLE.json OUT.tms
#include <stdio.h>

#include <algorithm>
#include <fstream>
#include <sstream>

#include "../../src/style_table.h"
#include "compile.h"

int main(int c, char **v) {
  if (c != 3) { fprintf(stderr, "usage: tools/make-style.sh STYLE.json OUT.tms\n"); return 2; }
  std::ifstream in(v[1]); std::stringstream s;
  if (!in || !(s << in.rdbuf())) { fprintf(stderr, "%s: cannot be read\n", v[1]); return 1; }
  StyleResult r; std::string why;
  if (!compileStyle(s.str(), &r, &why)) { fprintf(stderr, "%s: %s\n", v[1], why.c_str()); return 1; }
  for (const std::string &n : r.notes) printf("  %s\n", n.c_str());
  std::ofstream o(v[2], std::ios::binary);
  o << r.file; o.close();
  if (!o) { fprintf(stderr, "%s: cannot be written\n", v[2]); return 1; }
  const StyleFile *h = (const StyleFile *)r.file.data(); int most = 0;
  for (const auto &z : h->zoom) most = std::max(most, (int)z.len);
  printf("%s: %zu bytes, %d at a time\n", v[2], r.file.size(), most);
}
