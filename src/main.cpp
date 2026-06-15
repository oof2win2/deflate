// DEFLATE compressor/decompressor CLI (zlib-wrapped, RFC 1950).
//
//   deflate -c [-f] <file>        compress   -> <file>.z
//   deflate -d [-f] <file>.z      decompress -> <file>
//
// -c and -d are mutually exclusive (exactly one required); -f allows the output
// to overwrite an existing file. Flags may be clustered (-cf) and given in any
// order relative to the input filename.

#include "zlib/container.hpp"

#include <cstddef>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open input file: " + path);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f),
                                std::istreambuf_iterator<char>());
}

void write_file(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) throw std::runtime_error("cannot open output file: " + path);
    if (!f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size())))
        throw std::runtime_error("write failed: " + path);
}

bool file_exists(const std::string& path) {
    std::ifstream f(path);
    return f.good();
}

int usage(const char* prog) {
    std::cerr << "usage: " << prog << " -c|-d [-f] <file>\n"
              << "  -c  compress      <file> -> <file>.z\n"
              << "  -d  decompress    <file>.z -> <file>\n"
              << "  -f  overwrite an existing output file\n";
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    bool do_compress = false, do_decompress = false, force = false;
    std::string input;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg.size() >= 2 && arg[0] == '-') {
            for (size_t j = 1; j < arg.size(); j++) {
                switch (arg[j]) {
                    case 'c': do_compress = true; break;
                    case 'd': do_decompress = true; break;
                    case 'f': force = true; break;
                    default:
                        std::cerr << "error: unknown flag '-" << arg[j] << "'\n";
                        return usage(argv[0]);
                }
            }
        } else {
            if (!input.empty()) {
                std::cerr << "error: multiple input files\n";
                return usage(argv[0]);
            }
            input = arg;
        }
    }

    if (do_compress == do_decompress) {  // neither, or both
        std::cerr << "error: need exactly one of -c / -d\n";
        return usage(argv[0]);
    }
    if (input.empty()) {
        std::cerr << "error: no input file\n";
        return usage(argv[0]);
    }

    // derive the output filename
    std::string output;
    if (do_compress) {
        output = input + ".z";
    } else {
        if (input.size() < 3 || input.compare(input.size() - 2, 2, ".z") != 0) {
            std::cerr << "error: decompress input must end in '.z' (got: " << input << ")\n";
            return 1;
        }
        output = input.substr(0, input.size() - 2);
    }

    if (file_exists(output) && !force) {
        std::cerr << "error: output file exists: " << output << " (use -f to overwrite)\n";
        return 1;
    }

    try {
        if (do_compress) {
            auto raw = read_file(input);
            auto z = zlib::compress(raw.data(), raw.size());
            write_file(output, z);
        } else {
            auto z = read_file(input);
            auto raw = zlib::decompress(z.data(), z.size());
            write_file(output, raw);
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
