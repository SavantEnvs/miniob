// miniob configuration fuzzer: common::Ini::load (the `observer -f <conf>` ini parser) on the input
// written to a scratch file, then Ini::to_string as the observer does when it logs its config.
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <string>

#include "common/conf/ini.h"

static std::string g_path;

extern "C" int LLVMFuzzerInitialize(int *, char ***)
{
  const char *tmp = getenv("TMPDIR");
  std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/miniob_ini_XXXXXX";
  if (mkdtemp(tmpl.data()) == nullptr) {
    abort();
  }
  g_path = tmpl + "/observer.ini";
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  FILE *f = fopen(g_path.c_str(), "wb");
  if (f == nullptr) {
    abort();
  }
  if (size > 0 && fwrite(data, 1, size, f) != size) {
    abort();
  }
  fclose(f);
  {
    common::Ini ini;
    ini.load(g_path);
    std::string out;
    ini.to_string(out);
  }
  unlink(g_path.c_str());
  return 0;
}
