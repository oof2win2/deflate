# Examples

All examples assume the binary has been built at `out/build/deflate` and aliased:

```sh
deflate() { ./out/build/deflate "$@"; }
```

## Compress and decompress a file

```sh
$ printf 'the quick brown fox jumps over the lazy dog. %.0s' {1..2000} > text.txt
$ wc -c text.txt
   90000 text.txt

$ deflate -c text.txt          # produces text.txt.z
$ wc -c text.txt.z
     606 text.txt.z            # ~150x smaller

$ deflate -d text.txt.z -f     # produces text.txt (overwrite original)
$ wc -c text.txt
   90000 text.txt

$ diff text.txt <(deflate -d <(cat text.txt.z) 2>/dev/null) && echo OK
```

## Flag forms are interchangeable

```sh
deflate -c data.txt           # separate
deflate -cf data.txt          # clustered
deflate data.txt -c -f        # any order
```

## Overwrite protection

```sh
$ deflate -c notes.txt        # -> notes.txt.z
$ deflate -c notes.txt        # notes.txt.z already exists
error: output file exists: notes.txt.z (use -f to overwrite)
$ echo $?
1
$ deflate -c notes.txt -f     # -f allows it
```

## Interoperability with the system zlib

`.z` output is standard zlib, so it round-trips through other tools.

**Our output, decoded by Python's `zlib`:**

```sh
$ deflate -c text.txt
$ python3 -c "import zlib; \
  d = open('text.txt.z','rb').read(); \
  print(len(zlib.decompress(d)), 'bytes decoded')"
90000 bytes decoded
```

**Python's output, decoded by us:**

```sh
$ python3 -c "import zlib; \
  data = b'the quick brown fox. ' * 500 + bytes(range(256)); \
  open('py.z','wb').write(zlib.compress(data, 9)); \
  open('py.expected','wb').write(data)"
$ deflate -d py.z -f          # -> py
$ diff py py.expected && echo "round-trip OK"
round-trip OK
```

## Incompressible data uses stored blocks

Random data cannot be compressed; `deflate` detects this and emits a **stored**
(uncompressed) block instead of expanding the data through Huffman coding:

```sh
$ python3 -c "import os,sys; sys.stdout.buffer.write(os.urandom(1000))" > rand.bin
$ deflate -c rand.bin
$ wc -c rand.bin rand.bin.z
    1000 rand.bin
    1011 rand.bin.z        # +11 bytes overhead only (2 hdr + 5 stored + 4 Adler-32)
```

## Error cases

```sh
$ deflate text.txt           # no mode
error: need exactly one of -c / -d
$ echo $?
2

$ deflate -d notes.txt       # missing .z suffix
error: decompress input must end in '.z' (got: notes.txt)
$ echo $?
1
```
