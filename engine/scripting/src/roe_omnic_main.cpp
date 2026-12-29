// roe_omnic: transpile one .omni script to C++.
//   roe_omnic <in.omni> <out.cpp> [Stem]
// Stem defaults to the sanitized file stem (letters/digits only,
// first letter capitalized): game.omni -> OmniScript_Game +
// RegisterGame. Errors print "<file>:<line>: <message>" to stderr
// and exit 1, so build logs point at the .omni line.
#include "roe_omni.h"

#include <cctype>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

std::string DefaultStem(const std::string& path) {
    std::size_t slash = path.find_last_of("/\\");
    std::string base =
        slash == std::string::npos ? path : path.substr(slash + 1);
    std::size_t dot = base.find_last_of('.');
    if (dot != std::string::npos) base = base.substr(0, dot);
    std::string stem;
    for (char c : base)
        if (std::isalnum(static_cast<unsigned char>(c))) stem += c;
    if (stem.empty()) return "Script";
    if (std::isdigit(static_cast<unsigned char>(stem[0])))
        stem = "S" + stem;
    stem[0] =
        static_cast<char>(std::toupper(static_cast<unsigned char>(stem[0])));
    return stem;
}

bool ValidStem(const std::string& stem) {
    if (stem.empty() ||
        !(std::isalpha(static_cast<unsigned char>(stem[0])) ||
          stem[0] == '_'))
        return false;
    for (char c : stem)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_'))
            return false;
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        std::cerr << "usage: roe_omnic <in.omni> <out.cpp> [Stem]\n";
        return 1;
    }
    const std::string input_path = argv[1];
    const std::string output_path = argv[2];
    const std::string stem = argc == 4 ? argv[3] : DefaultStem(input_path);
    if (!ValidStem(stem)) {
        std::cerr << input_path << ":0: '" << stem
                  << "' is not a usable class name stem\n";
        return 1;
    }

    std::ifstream input(input_path, std::ios::binary);
    if (!input) {
        std::cerr << input_path << ":0: cannot open file\n";
        return 1;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();

    const roe::omni::TranspileResult result =
        roe::omni::TranspileOmni(buffer.str(), input_path, stem);
    if (!result.success) {
        std::cerr << input_path << ":" << result.error_line << ": "
                  << result.error << "\n";
        return 1;
    }

    std::ofstream output(output_path, std::ios::binary);
    if (!output) {
        std::cerr << output_path << ":0: cannot open file for writing\n";
        return 1;
    }
    output << result.cpp;
    if (!output) {
        std::cerr << output_path << ":0: writing failed\n";
        return 1;
    }
    return 0;
}
