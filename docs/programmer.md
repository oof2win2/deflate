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


### Compression

The three step compression pipeline utilizes LZ77 for compressing the input bytes first.
It has a 32KB sliding window of past data, and for each new 3 byte tuple, it checks if a
sequence with those 3 bytes has appeared in the sliding window.

If a sequence has appeared, it emits a "reference" symbol, allowing up to 258 bytes to be encoded
with a single symbol. The 3 byte tuples are checked via a hash table created with a linked list.
The index of the latest match lives at `head[hash]`, the previous lives at
`prev[prev_index % LZ77_WINDOW_SIZE]` - replace `prev_index` with any previous match index.
The linked list allows any number of matches within the sliding window to be referenced to
each other. Once going through the linked list, the best (longest) match is always chosen.

The second step of the compression pipeline is Huffman coding. We first create a Huffman tree
based on the input. This tree allows us to assign shorter codes than full bytes to the bytes.
We effectively give the shortest bit sequence to the most common byte, the second shortest to
the second most common byte etc. This allows us to compress the file efficiently, as the
most frequent bytes take the lowest space to encode.

Huffman trees work by iteratively merging the least frequent symbols to form a binary tree.
We do this so that during the binary tree traversal, each right node will add a `1` to the
Huffman code, whilst each traversal left will add a `0` to the code. All of the symbols
live in leaf nodes, which means that there is no code collision.

Huffman trees are created by creating heap of frequency-symbol pairs. The two least frequent
codes are iteratively taken and merged into a new symbol. If only one code remains, it is our
Huffman tree.

### Decompression

The Huffman tree is reconstructed at the start of decompression. We decode the tree from the
compressed file, and then decode the compressed data byte by byte. For each decoded byte, we
pass it into our LZ77 decoder. This again has a sliding window, and each LZ77 match allows it
to copy data from the window into the output buffer.

### Algorithm Choice

The DEFLATE algorithm was chosen due to it having many existing use-cases (such as HTTP),
which allows interfacing with many functioning programs. It is fully specified via RFC 1951,
allowing anyone else to implement it and have compatible data compression and decompression.

The wrapper around DEFLATE (zlib) was chosen due to its simplicity, as it only adds
a few bytes as headers on top of the existing DEFLATE data, and allows it to be compressed
and decompressed via standard zlib-compatible tools.

Hashes are computed via FNV-1a due to its speed and relatively low collision rate, as it was
created for hash tables, being previously used in Python for this purpose.

### Alternative solutions

Alternative hashing algorithms could have been chosen (such as SipHash), however, they are a lot
more complex and do not provide much benefit - there are only 32K hashes within the window, and
the linked list architecture allows us to find the best match anyways. A more complex hashing
algorithm could decrease the speed of compression and would heavily increase the complexity of
the code for low benefits.

The zlib container was chosen due to its low overhead and interoperability with many existing tools.
gzip could have been used as well, but gzip has overhead used by the filesystem - data such as 
`mtime`, the OS, filename and file comments. This is not important for compression itself.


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

## Building the project

I started building the project by first implementing LZ77. Initially it used pointers for data,
but pointer arithmetic caused me way too many segmentation faults, and it did not carry any tangible
benefit over storing indices into the window.

After LZ77 compression & decompression were both done, I started working on Huffman trees. These
took a while to understand for me, so simply building the trees was difficult. Additionally, it
was important to verify that the algorithm outputs the *correct* Huffman tree - writing test cases
for all of this was relatively difficult, but manageable. After Huffman trees were done,
writing the final Huffman encoding was very simple - essentially just outputting the correct
output symbol for each symbol on the input.

Writing tests for each individual piece of code was very important to me. For things like a game,
it's relatively easy to figure out if there is a bug somewhere - it's just visible. For dealing
with compression of bytes, it's just not possible to "see" the bugs, they just appear - this was
something that I ran into during LZ77 decoding, and from then on I was writing a lot more tests.

## TODO

- Streaming architecture for the whole compression algorithm based on fixed-size blocks, it would buffer even less data in memory.
- Faster `findMatch` algorithm, it's the hottest code path and any improvements there would naturally lead to performance improvements.
- Benchmarks, both for performance and compression ratios.

## Final thoughts

DEFLATE was very interesting as a project - reading RFC documentation and having to figure out
what was intended, cross-referencing various sources for things that were unclear, researching
more in depth for concepts that weren't explained well in RFCs. This was the most difficult part
of the project - not writing the code, but trying to understand *what* code to write. I haven't
checked, but I don't think there are that many reference implementations. Even if there were,
trying to understand someone else's implementation without understanding what the code itself
does would be basically impossible.
