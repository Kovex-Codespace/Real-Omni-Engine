#include "roe_cli.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc > 0) {
#ifdef _WIN32
        _putenv_s("ROE_CLI_SELF_PATH", argv[0]);
#else
        setenv("ROE_CLI_SELF_PATH", argv[0], 1);
#endif
    }
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
    return roe::cli::RunCli(args, std::cout, std::cerr);
}
