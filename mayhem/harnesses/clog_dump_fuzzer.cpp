// miniob redo-log (clog) file fuzzer: runs the `clog_dump` tool's own dump_file() (tools/clog_dump.cpp,
// compiled in verbatim with its main() renamed) on the input written to a scratch clog_N.log file:
// LogFileReader::iterate header/payload reading plus every module's log-entry stringifier.
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define main clog_dump_main
#include "../../tools/clog_dump.cpp"
#undef main

static std::string g_path;

extern "C" int LLVMFuzzerInitialize(int *, char ***)
{
  const char *tmp = getenv("TMPDIR");
  std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/miniob_clog_XXXXXX";
  if (mkdtemp(tmpl.data()) == nullptr) {
    abort();
  }
  g_path = tmpl + "/clog_0.log";
  // the dump is printed to stdout like the tool does; silence it so the fuzzer is not I/O bound
  if (freopen("/dev/null", "w", stdout) == nullptr) {
    abort();
  }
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
  dump_file(filesystem::path(g_path));
  unlink(g_path.c_str());
  return 0;
}
