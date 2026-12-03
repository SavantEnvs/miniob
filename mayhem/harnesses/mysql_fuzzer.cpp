// MySQL wire-protocol fuzzer for miniob (`observer -P mysql`): the input is the raw byte stream a
// client sends on a connection. MysqlCommunicator::init sends the server handshake, then
// SqlTaskHandler::handle_event reads packets (first the handshake response, then commands such as
// COM_QUERY) and runs each query through the SQL pipeline, encoding the result set back in MySQL
// format, until the stream ends or the server drops the connection. The client side is a
// socketpair; a thread drains the server's replies.
//
// Per input: a fresh database directory and DefaultHandler, so each input's result depends only on
// that input.
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include "common/global_context.h"
#include "net/mysql_communicator.h"
#include "net/sql_task_handler.h"
#include "session/session.h"
#include "storage/default/default_handler.h"

static std::filesystem::path g_scratch;

extern "C" int LLVMFuzzerInitialize(int *, char ***)
{
  const char *tmp = getenv("TMPDIR");
  std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/miniob_mysql_XXXXXX";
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

static void feed(int fd, const uint8_t *data, size_t size)
{
  while (size > 0) {
    ssize_t n = ::send(fd, data, size, MSG_NOSIGNAL);
    if (n <= 0) {
      break;
    }
    data += n;
    size -= (size_t)n;
  }
  ::shutdown(fd, SHUT_WR);  // end of the client's stream
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  std::filesystem::path base = g_scratch / "miniob";
  std::error_code ec;
  std::filesystem::remove_all(base, ec);

  GCTX.handler_ = new DefaultHandler();
  if (OB_FAIL(GCTX.handler_->init(base.c_str(), "vacuous", "vacuous", "heap"))) {
    abort();
  }

  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
    abort();
  }
  int client_out = dup(fds[0]);
  std::thread drainer(drain, fds[0]);
  std::thread feeder(feed, client_out, data, size);

  {
    MysqlCommunicator communicator;
    // init only writes the server handshake to a fresh socket; it cannot fail on input
    if (OB_FAIL(communicator.init(fds[1], std::make_unique<Session>(Session::default_session()), "fuzz"))) {
      abort();
    }
    SqlTaskHandler handler;
    while (!OB_FAIL(handler.handle_event(&communicator))) {
    }
    // the communicator's destructor closes fds[1]
  }
  feeder.join();
  drainer.join();
  ::close(client_out);
  ::close(fds[0]);

  delete GCTX.handler_;
  GCTX.handler_ = nullptr;
  std::filesystem::remove_all(base, ec);
  return 0;
}
