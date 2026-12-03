// SQL session fuzzer for miniob: each input is a newline-separated SQL script, run statement by
// statement through the server's own request path (PlainCommunicator::read_event ->
// SqlTaskHandler::handle_event -> parse/resolve/optimize/execute -> PlainCommunicator::write_result),
// exactly as `observer` serves a client connection. The client side is a socketpair: the harness
// writes one NUL-terminated statement, a drain thread consumes the replies.
//
// Per input: a fresh database directory and a fresh DefaultHandler (the state an `observer` starts
// with on an empty data dir), so each input's result depends only on that input. Nothing is kept
// across inputs except the scratch directory path.
//
// MINIOB_TRX_KIT / MINIOB_LOG_HANDLER select the transaction model and durability, as the
// observer's `-t` and `-d` flags do (sql: vacuous/vacuous, sql_mvcc: mvcc/disk).
//
// With MINIOB_LOAD_DATA (load_data target) the input is instead a data file: it is written to a
// scratch file and loaded with `LOAD DATA INFILE` into a fixed table with one column of each type,
// then read back, i.e. LoadDataExecutor's CSV splitting and per-type value parsing.
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include "common/global_context.h"
#include "net/plain_communicator.h"
#include "net/sql_task_handler.h"
#include "session/session.h"
#include "storage/default/default_handler.h"

#ifndef MINIOB_TRX_KIT
#define MINIOB_TRX_KIT "vacuous"
#endif
#ifndef MINIOB_LOG_HANDLER
#define MINIOB_LOG_HANDLER "vacuous"
#endif

static std::filesystem::path g_scratch;

extern "C" int LLVMFuzzerInitialize(int *, char ***)
{
  const char *tmp = getenv("TMPDIR");
  std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/miniob_fuzz_XXXXXX";
  if (mkdtemp(tmpl.data()) == nullptr) {
    abort();
  }
  g_scratch = tmpl;
  return 0;
}

static void drain(int fd)
{
  char buf[65536];
  while (::read(fd, buf, sizeof(buf)) > 0) {
  }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  std::filesystem::path base = g_scratch / "miniob";
  std::error_code ec;
  std::filesystem::remove_all(base, ec);

  GCTX.handler_ = new DefaultHandler();
  if (OB_FAIL(GCTX.handler_->init(base.c_str(), MINIOB_TRX_KIT, MINIOB_LOG_HANDLER, "heap"))) {
    abort();  // an empty fresh directory must always initialize
  }

  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
    abort();
  }
  std::thread drainer(drain, fds[0]);

#ifdef MINIOB_LOAD_DATA
  std::filesystem::path infile = g_scratch / "load_data.csv";
  {
    FILE *f = fopen(infile.c_str(), "wb");
    if (f == nullptr || (size > 0 && fwrite(data, 1, size, f) != size)) {
      abort();
    }
    fclose(f);
  }
  std::string script = "create table t(id int, name char(8), score float, vec vector(3));\n"
                       "create index ti on t(id);\n"
                       "load data infile '" + infile.string() + "' into table t;\n"
                       "select * from t;\n"
                       "select id, score from t where id > 1 order by score;\n";
  data = reinterpret_cast<const uint8_t *>(script.data());
  size = script.size();
#endif
  {
    PlainCommunicator communicator;
    if (OB_FAIL(communicator.init(fds[1], std::make_unique<Session>(Session::default_session()), "fuzz"))) {
      abort();
    }
    SqlTaskHandler handler;

    // PlainCommunicator reads one request of at most 8192 bytes ending in '\0'.
    const size_t max_stmt = 8000;
    size_t pos = 0;
    while (pos < size) {
      const uint8_t *nl = static_cast<const uint8_t *>(memchr(data + pos, '\n', size - pos));
      size_t end = nl ? (size_t)(nl - data) : size;
      std::string stmt(reinterpret_cast<const char *>(data + pos), end - pos);
      pos = end + 1;
      size_t z = stmt.find('\0');
      if (z != std::string::npos) {
        stmt.resize(z);
      }
      if (stmt.size() > max_stmt) {
        stmt.resize(max_stmt);
      }
      if (stmt.find_first_not_of(" \t\r") == std::string::npos) {
        continue;
      }
      stmt.push_back('\0');
      if (::write(fds[0], stmt.data(), stmt.size()) != (ssize_t)stmt.size()) {
        break;
      }
      if (OB_FAIL(handler.handle_event(&communicator))) {
        break;
      }
    }
    // communicator's destructor closes fds[1] (and destroys the session and its trx)
  }
  drainer.join();
  ::close(fds[0]);

  delete GCTX.handler_;
  GCTX.handler_ = nullptr;
  std::filesystem::remove_all(base, ec);
  return 0;
}
