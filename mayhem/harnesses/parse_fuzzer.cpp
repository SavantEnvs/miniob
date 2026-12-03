// miniob SQL parser fuzzer: the flex/bison front end (parse(), sql/parser/parse.h) the server runs on
// every request, including construction and destruction of the parsed statement/expression trees.
#include <stddef.h>
#include <stdint.h>

#include <string>

#include "sql/expr/expression.h"
#include "sql/parser/parse.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  std::string sql(reinterpret_cast<const char *>(data), size);  // parse() takes a C string
  ParsedSqlResult result;
  parse(sql.c_str(), &result);
  return 0;
}
