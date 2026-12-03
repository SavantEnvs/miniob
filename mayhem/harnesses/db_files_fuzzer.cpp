// miniob on-disk database fuzzer: what `observer -t mvcc -d` reads when it starts on an existing data
// directory. Once, a small database (one table with a B+tree index and a few rows, MVCC
// transactions, disk redo log) is created through SQL and closed. Per input, that directory is copied,
// the first input byte selects one of its files and the rest of the input replaces it:
//   0: t.table (table meta JSON)   1: t.data (heap pages)   2: t-i.index (B+tree pages)
//   3: clog/clog_0.log (redo log)  4: dblwr.db (double-write buffer)
// then DefaultHandler::init opens the database (Db::init -> table open, double-write recovery, redo
// log replay) and fixed queries scan the table and its index through the normal request path.
// Each input starts from the same pristine copy, so its result depends only on that input.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#include <filesystem>
#include <sstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "common/global_context.h"
#include "json/json.h"
#include "net/plain_communicator.h"
#include "net/sql_task_handler.h"
#include "session/session.h"
#include "storage/buffer/page.h"
#include "storage/db/db.h"
#include "storage/default/default_handler.h"

static std::filesystem::path g_scratch;

static void drain(int fd)
{
  char buf[65536];
  while (::read(fd, buf, sizeof(buf)) > 0) {
  }
}

// open the database in `base`, run `stmts` through PlainCommunicator, close it
static void run_session(const std::filesystem::path &base, const std::vector<std::string> &stmts, bool must_open)
{
  GCTX.handler_ = new DefaultHandler();
  if (OB_FAIL(GCTX.handler_->init(base.c_str(), "mvcc", "disk", "heap"))) {
    if (must_open) {
      abort();
    }
    delete GCTX.handler_;
    GCTX.handler_ = nullptr;
    return;
  }
  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
    abort();
  }
  std::thread drainer(drain, fds[0]);
  {
    PlainCommunicator communicator;
    if (OB_FAIL(communicator.init(fds[1], std::make_unique<Session>(Session::default_session()), "fuzz"))) {
      abort();
    }
    SqlTaskHandler handler;
    for (const std::string &s : stmts) {
      if (::write(fds[0], s.c_str(), s.size() + 1) != (ssize_t)s.size() + 1) {
        break;
      }
      if (OB_FAIL(handler.handle_event(&communicator))) {
        break;
      }
    }
  }
  drainer.join();
  ::close(fds[0]);
  if (!must_open) {
    // A fuzzed page or log can leave a page LSN above anything the redo log will ever flush; the
    // teardown sync (DefaultHandler::destroy -> flush_all_pages -> DiskLogHandler::wait_lsn) then
    // polls forever. Stopping the log handler first makes wait_lsn return (its loop checks
    // running_); the log thread still drains buffered entries before it exits.
    Db *db = GCTX.handler_->find_db("sys");
    if (db != nullptr) {
      db->log_handler().stop();
    }
  }
  delete GCTX.handler_;
  GCTX.handler_ = nullptr;
}

extern "C" int LLVMFuzzerInitialize(int *, char ***)
{
  const char *tmp = getenv("TMPDIR");
  std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/miniob_dbfiles_XXXXXX";
  if (mkdtemp(tmpl.data()) == nullptr) {
    abort();
  }
  g_scratch = tmpl;
  run_session(g_scratch / "pristine",
      {"create table t(id int, name char(8), score float);",
          "create index i on t(id);",
          "insert into t values(1, 'ab', 1.5);",
          "insert into t values(2, 'cd', 2.5);",
          "insert into t values(3, 'ef', 3.5);",
          "begin;",
          "update t set score = 9.5 where id = 2;",
          "delete from t where id = 3;",
          "commit;"},
      true);
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static const char *const files[] = {"t.table", "t.data", "t-i.index", "clog/clog_0.log", "dblwr.db"};
  if (size < 1) {
    return -1;
  }
  // Precondition: a table data file always holds at least its header page. miniob writes that page
  // when it creates the file (DiskBufferPool::create_file) and only ever grows the file by whole
  // pages, so a shorter t.data is not a file miniob can leave behind. Upstream does not handle it:
  // DiskBufferPool::open_file fails its header read, HeapTableEngine::open ignores init()'s return
  // code, the table stays registered with a null buffer pool, and the first scan dereferences it
  // (heap_table_engine.cpp:108). Skipping such inputs keeps that one known bug from ending every run.
  if (data[0] % 5 == 1 && size - 1 < sizeof(Page)) {
    return -1;
  }
  // Precondition: a table meta file that parses as JSON has the shape TableMeta::serialize always
  // writes: a top-level object whose "indexes" entries are objects. TableMeta::deserialize type-checks
  // every member but never the top-level value, and IndexMeta::from_json never its entry, so
  // jsoncpp's operator[] throws an uncaught Json::LogicError (table_meta.cpp:229, index_meta.cpp:45)
  // that terminates the process. Text that is not JSON, or an object with wrong members, still runs.
  if (data[0] % 5 == 0) {
    std::istringstream      is(std::string(reinterpret_cast<const char *>(data + 1), size - 1));
    Json::Value             root;
    Json::CharReaderBuilder builder;
    std::string             errors;
    if (Json::parseFromStream(builder, is, &root, &errors)) {
      if (!root.isObject()) {
        return -1;
      }
      const Json::Value &indexes = root["indexes"];
      if (indexes.isArray()) {
        for (const Json::Value &index : indexes) {
          if (!index.isObject() && !index.isNull()) {
            return -1;
          }
        }
      }
    }
  }
  std::filesystem::path base = g_scratch / "work";
  std::error_code ec;
  std::filesystem::remove_all(base, ec);
  std::filesystem::copy(g_scratch / "pristine", base, std::filesystem::copy_options::recursive, ec);
  if (ec) {
    abort();
  }
  std::filesystem::path target = base / "db" / "sys" / files[data[0] % 5];
  FILE *f = fopen(target.c_str(), "wb");
  if (f == nullptr || (size > 1 && fwrite(data + 1, 1, size - 1, f) != size - 1)) {
    abort();
  }
  fclose(f);
  // One explicit transaction: with the disk log handler every commit waits ~100-200 ms for the log
  // thread (DiskLogHandler::wait_lsn polls), so autocommitting each statement made a run take ~0.8 s.
  // (Not rollback: rolling back the insert hits UB in BplusTreeIndex::delete_entry on every input.)
  run_session(base,
      {"begin;", "select * from t;", "select id, score from t where id > 1;", "select * from t where id = 2;",
          "insert into t values(4, 'gh', 4.5);", "select * from t where score > 2.0;", "commit;"},
      false);
  std::filesystem::remove_all(base, ec);
  return 0;
}
