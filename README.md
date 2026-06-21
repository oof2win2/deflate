# DEFLATE - compressor / decompressor

A from-scratch implementation of the DEFLATE compression algorithm (RFC 1951),
wrapped in a zlib container (RFC 1950), with a gzip-style command-line tool.

- **LZ77** stage with a 32 KB sliding window and hash-chain match finding
- **Huffman** stage that builds length-limited canonical codes and auto-selects
  the cheapest block type - fixed, dynamic, or stored - per block (the same
  trade-off zlib makes)
- **zlib container**: standard `78 9c` header + big-endian Adler-32 trailer, so
  output is interchangeable with the system `zlib` / Python's `zlib` module

The output is **interoperable** with the reference zlib in both directions: our
compressed streams decode with the system zlib, and we decode zlib's streams.

## Building

Requires a C++23 compiler and CMake ≥ 4.3.

```sh
make configure && make build   # configure (cmake) + compile
make test                      # build + run the test suite (GoogleTest + ctest)
```

This produces the `out/build/deflate` executable.

## Usage

```
deflate -c [-f] <file>        # compress   <file>     -> <file>.z
deflate -d [-f] <file>.z      # decompress <file>.z   -> <file>
```

Exactly one of `-c` / `-d` is required. `-f` forces overwriting an existing
output file. Flags may be clustered (`-cf`) and given in any order. Compress
always appends `.z`; decompress requires the input to end in `.z` and strips it.

See the [user documentation](docs/user.md) for details and
[examples](docs/examples.md) for worked sessions, including round-trips against
the system zlib.

## Documentation

- [User documentation](docs/user.md) - CLI flags, file handling, exit codes
- [Examples](docs/examples.md) - worked compression/decompression/interop sessions
- [Programmer documentation](docs/programmer.md) - architecture, file layout, key classes, design decisions

## Project layout

```
src/
  main.cpp                 CLI entry point
  zlib/container.hpp       RFC 1950 wrapper: Adler-32 + compress/decompress
  lz77/                    LZ77 compressor + decompressor, constants, symbols
  huffman/                 canonical Huffman encoder + decoder, tree builder
  bitops/                  LSB-first BitReader / BitWriter
  utils/                   circular buffer, FNV-1a hash
```
