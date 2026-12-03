// miniob oblsm manifest fuzzer: what ObLsm::open reads when it reopens an existing LSM directory.
// Per input, a fresh directory holds `CURRENT` (naming manifest 0) and `0.mf` = the input, i.e. the
// manifest's length-prefixed JSON records (ObManifest::recover -> ObManifestSnapshot /
// ObManifestCompaction / ObManifestNewMemtable::from_json); ObLsmImpl::recover then rebuilds the
// sstable levels from them and writes a new manifest snapshot. On success one put and an iterator
// scan + seek run through the reopened LSM, as oblsm_cli's put/scan do.
#include <stdio.h>
#include <stdlib.h>

#include <filesystem>
#include <memory>
#include <string>

#include "oblsm/include/ob_lsm.h"
#include "oblsm/include/ob_lsm_iterator.h"
#include "oblsm/include/ob_lsm_options.h"

using namespace oceanbase;

static std::filesystem::path g_scratch;

static void write_file(const std::filesystem::path &p, const uint8_t *data, size_t size)
{
  FILE *f = fopen(p.c_str(), "wb");
  if (f == nullptr || (size > 0 && fwrite(data, 1, size, f) != size)) {
    abort();
  }
  fclose(f);
}

extern "C" int LLVMFuzzerInitialize(int *, char ***)
{
  const char *tmp = getenv("TMPDIR");
  std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/miniob_oblsm_XXXXXX";
  if (mkdtemp(tmpl.data()) == nullptr) {
    abort();
  }
  g_scratch = tmpl;
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  std::filesystem::path dir = g_scratch / "lsm";
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    abort();
  }
  write_file(dir / "CURRENT", reinterpret_cast<const uint8_t *>("0"), 1);
  write_file(dir / "0.mf", data, size);

  ObLsmOptions options;
  ObLsm *lsm = nullptr;
  RC rc = ObLsm::open(options, dir.string(), &lsm);  // sets lsm even when it fails
  if (rc == RC::SUCCESS && lsm != nullptr) {
    // not ObLsm::get: it locks mu_ and then calls new_iterator, which locks it again (self-deadlock
    // on every call upstream), so lookups go through the iterator directly
    lsm->put("key1", "value1");
    std::unique_ptr<ObLsmIterator> it(lsm->new_iterator(ObLsmReadOptions()));
    if (it) {
      int n = 0;
      for (it->seek_to_first(); it->valid() && n < 64; it->next(), n++) {
        (void)it->key();
        (void)it->value();
      }
      it->seek("key");
    }
  }
  delete lsm;
  std::filesystem::remove_all(dir, ec);
  return 0;
}
