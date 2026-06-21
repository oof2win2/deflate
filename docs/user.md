# User documentation

`deflate` is a command-line compressor and decompressor. It reads a file,
compresses or decompresses it, and writes the result. The compressed format is
**zlib** (RFC 1950): a standard two-byte header, a raw DEFLATE stream, and a
four-byte Adler-32 checksum. This means `.z` files produced by `deflate` can be
read by any zlib-compatible tool (Python's `zlib`, the C `zlib`
library), and `deflate` can decompress files those tools produce.

## Synopsis

```
deflate -c [-f] <file>          compress   <file>     -> <file>.z
deflate -d [-f] <file>.z        decompress <file>.z   -> <file>
```

## Flags

| Flag | Meaning |
|------|---------|
| `-c` | **Compress** the input file, writing `<file>.z`. |
| `-d` | **Decompress** the input file `<file>.z`, writing `<file>` (`.z` stripped). |
| `-f` | **Force** - overwrite an existing output file. |

Exactly one of `-c` and `-d` must be given (using both, or neither, is an
error). `-f` is optional. Flags may be into a single argument
(`-cf`, `-fc`) or given separately (`-c -f`), and may appear in any order
relative to the input filename.

## File-name handling

- **Compress** always appends `.z` to the input name for the output. It does not
  look at the input extension.
- **Decompress** requires the input file name to end in `.z`; it removes those
  two characters to form the output name. If the input does not end in `.z`,
  the program exits with an error.

## Overwrite behaviour

If the output file already exists, `deflate` refuses to overwrite it and exits
with an error. Pass `-f` to allow overwriting. The *input* file is never
modified or deleted.

## Exit codes

| Code | Meaning |
|------|---------|
| `0`  | Success. |
| `1`  | Runtime error - output exists (no `-f`), file not found, corrupt or truncated input, Adler-32 mismatch, etc. |
| `2`  | Usage error - bad or missing flags, no input file, multiple input files. |

Diagnostics are printed to standard error.

## Notes and limitations

- The compression window is 32 KB (the DEFLATE maximum).
- Each file is compressed as a single DEFLATE block whose type (fixed Huffman,
  dynamic Huffman, or stored) is chosen to minimise size. The stored option is
  only available for files up to 65535 bytes (the single-block limit); larger
  incompressible inputs fall back to Huffman coding.
- Decompression validates the zlib header and verifies the Adler-32 checksum,
  rejecting corrupted input.
