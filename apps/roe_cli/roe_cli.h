#pragma once
#include <iosfwd>
#include <string>
#include <vector>
namespace roe::cli {
// Runs one CLI invocation. Returns a process exit code: 0 success,
// 1 runtime/validation failure, 2 usage error. Streams are injectable
// so tests can drive the CLI headlessly.
int RunCli(const std::vector<std::string>& args, std::ostream& out, std::ostream& err);
const char* Version() noexcept;
} // namespace roe::cli
