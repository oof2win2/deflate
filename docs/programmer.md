# Programmer documentation

This document explains the architecture, file layout, key data structures, and
the non-obvious design decisions in the DEFLATE implementation. The authoritative
reference for the wire format is [RFC 1951](https://datatracker.ietf.org/doc/html/rfc1951)
(DEFLATE) and [RFC 1950](https://datatracker.ietf.org/doc/html/rfc1950) (zlib).

## Overview

Compression is a three-stage pipeline, mirroring the reference zlib:

```
input bytes ──► LZ77 (matches) ──► Huffman (symbols) ──► zlib container
                     LZ77Compressor       BlockHuffmanEncoder        zlib::compress
```

1. **LZ77** replaces repeated byte runs with (distance, length) back-references
   using a 32 KB sliding window and hash chains.
2. **Huffman** codes the LZ77 symbol stream. It builds length-limited canonical
   codes and, per block, picks the cheapest of three block types.
3. **zlib container** wraps the raw DEFLATE bitstream with a header and an
   Adler-32 checksum.

Decompression reverses this: parse the zlib container, decode DEFLATE blocks
(`DeflateDecoder`), and verify the checksum.

## File layout

```
src/
  main.cpp                    CLI: arg parsing, file I/O, error reporting
  zlib/
    container.hpp             zlib wrapper: Adler-32, compress(), decompress()
  lz77/
    compress.hpp              LZ77Compressor - sliding window + hash chains
    decompress.hpp            standalone LZ77 stream decoder (test helper)
    shared.hpp                LZ77Symbol (literal | match), operator==
    consts.hpp                window size, min/max match, hash size
  huffman/
    encode.hpp                BlockHuffmanEncoder - fixed/dynamic/stored emit
    decode.hpp                DeflateDecoder + HuffmanDecoder (canonical)
    huffman_tree.cpp/.hpp     optimal Huffman code-length builder + length limiting
    consts.hpp                length/distance code tables, alphabet sizes
  bitops/
    bitreader.hpp             MSB-first reader, byte alignment
    bitwriter.hpp             LSB-first writer, byte alignment
  utils/
    circular_arr.hpp          fixed-capacity ring buffer
    fnv1a.hpp/.cpp            FNV-1a hash for the 3-byte LZ77 hash key
```

Each stage is header-only except `huffman_tree.cpp` and `fnv1a.cpp`, which are
compiled into both the `deflate` binary and the test executable.

## Key classes

### `LZ77Compressor` (`lz77/compress.hpp`)

Byte-at-a-time push API. Bytes accumulate in a 32 KB ring buffer
(`CircularArray`). Once enough lookahead has arrived (`>= LZ77_MAX_MATCH_LEN`),
`step()` runs:

- Hash the 3 bytes at the current position (FNV-1a → 15-bit bucket).
- Walk the **hash chain** rooted at `head[hash]`, linked through `prev[pos %
  WINDOW]`, measuring each candidate against the lookahead.
- Emit the longest match of `>= 3` bytes, or fall back to a literal.

Positions are tracked in **absolute stream coordinates**. The hash tables store
absolute positions, and `readAtAbsolutePos(p)` maps an absolute position to a
ring index via `windowFloor()` (see "Design decisions" below). This keeps the
ring buffer and the hash tables cleanly decoupled.

### `BlockHuffmanEncoder` (`huffman/encode.hpp`)

Consumes `LZ77Symbol`s, accumulating per-block symbol frequencies. Three emit
paths:

- `flush(is_final)` - fixed Huffman (BTYPE 01).
- `flush_dynamic(is_final)` - dynamic Huffman (BTYPE 10): builds length-limited
  lit/len + distance trees, RLE-encodes their code lengths, builds the 7-bit
  code-length tree, and emits the full dynamic header + data.
- `flush_best(is_final, raw, raw_len)` - **auto-select**: costs all three block
  types and emits the smallest. This is what the CLI uses.

The dynamic path is split into `prepare_dynamic()` (build + cost) and
`emit_dynamic(plan)` so the cost estimate and the actual emit share one tree
build - the selection decision is always consistent with what is written.

### `DeflateDecoder` / `HuffmanDecoder` (`huffman/decode.hpp`)

`DeflateDecoder` loops over blocks, dispatching on BTYPE to stored / fixed /
dynamic handlers. `HuffmanDecoder` is a canonical-code decoder built from a
symbol→length table: it counts codes per length, derives `first_code[length]`
and `first_symbol_index[length]`, sorts symbols into (length, value) order, then
decodes by reading bits MSB-first and probing each length.

### `zlib::compress` / `zlib::decompress` (`zlib/container.hpp`)

Thin wrappers tying the stages together and adding the RFC 1950 framing:
two-byte `CMF`/`FLG` header (`78 9c`), raw DEFLATE, and a big-endian Adler-32.
Decompress validates the header and **verifies the checksum**, throwing on
mismatch.

## Bit ordering

DEFLATE packs values LSB-first within each byte, but Huffman codes are assigned
MSB-first. This is the easiest place to get the format wrong; the codebase
handles it as follows:

- `BitWriter` emits bits LSB-first; `BitReader` reads them MSB-first.
- Canonical Huffman codes are pre-`reverse_bits`'d before being handed to
  `BitWriter`, so the MSB-first code comes out correctly on the wire.
- The decoder reconstructs codes MSB-first as it reads (`code = (code<<1) |
  bit`), matching the canonical assignment.

This round-trips correctly against the system zlib in both directions
(see `ZlibContainer.Interop_*` tests).

## Design decisions

### Absolute positions + `windowFloor()` (LZ77 correctness)

The hash tables index by **absolute** stream position, and the ring buffer
holds the last 32 KB. The oldest live byte is at absolute position
`windowFloor() = totalBytesPushed - WINDOW` (0 until the window fills).
`readAtAbsolutePos(p)` reads `window[p - windowFloor()]`.

### Length-limited Huffman via Kraft-excess rotation

DEFLATE caps Huffman codes at 15 bits (lit/len, distance) and 7 bits
(code-length alphabet). A naive optimal-length assignment can exceed these.
`build_huffman_tree(freqs, count, max_length)` first computes the unconstrained
optimal lengths, then - while any code exceeds `max_length` - finds the longest
over-length code, the shortest under-length code with leftover Kraft budget, and
rotates one bit of length from the former to the latter. Each rotation lowers
the scaled Kraft sum by exactly 1, and the loop is terminated by the Kraft
excess (rather than zlib's `overflow -= 2`), so it converges correctly for
arbitrary alphabets and caps while keeping the code a complete prefix code.

To guarantee a usable (complete) tree even when the input contains fewer than
two non-zero frequencies, `build_deflate_lengths` injects dummy symbols at the
lowest indices - matching zlib.

### Per-block type auto-selection (`flush_best`)

For each block the encoder costs three options and emits the smallest:

- **fixed** - `Σ freq·fixed_length + extra_bits`
- **dynamic** - `Σ freq·dynamic_length + extra_bits + header_bits`
- **stored** - `raw_len + 5` (only when `raw_len ≤ 65535`, since a single
  stored block's `LEN` field is 16-bit)

Costs are compared in whole bytes (rounded up), including the 3-bit block
header.

### Single block, whole-file buffering

The encoder buffers the entire input as `LZ77Symbol`s and writes one final
block. This is simple and correct, and for typical files the memory cost is
fine. Splitting into multiple blocks (to bound memory and exploit local
statistics, as zlib does every ~16 K symbols) is a known follow-up issue.
The `flush_best` code is already block-local, so the
selection logic needs no change when multi-block lands.

### `≥ 2` codes per tree

A Huffman alphabet needs at least two symbols to form a complete code. When a
block has fewer (e.g. a block of all-distinct literals has zero distance
symbols), `build_deflate_lengths` adds dummy frequencies at the lowest indices.
This keeps every emitted tree decodable.

## Testing

The test suite (GoogleTest, run via `make test`) covers:

- **Bit ordering** and canonical-code construction round-tripped against zlib.
- **Huffman tree** optimality (exhaustive DP comparison) and length-limiting
  correctness (3000-case fuzz at the 15- and 7-bit caps).
- **Encoder** fixed/dynamic/stored blocks round-tripped through *both* the
  system zlib and our own `DeflateDecoder`.
- **LZ77** including a 60 KB input that exercises the 32 KB window slide.
- **zlib container** self round-trips, both-direction zlib interop, stored-block
  sizing, header/checksum validation, and corrupt-input rejection.

There are 65 tests in total.

## Build system

CMake (C++23). The `deflate` executable links `main.cpp` + `fnv1a.cpp` +
`huffman_tree.cpp`; the `tests` executable additionally compiles every
`*_test.cpp`. GoogleTest is fetched via `FetchContent` (pinned to v1.17.0). The
system `zlib` is used only by the tests (interop checks), not by the codec
itself.
