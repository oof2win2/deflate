// End-to-end tests for the zlib container (RFC 1950): our compress/decompress
// must round-trip, and must interoperate with the system zlib in BOTH
// directions (we accept zlib's output and zlib accepts ours).
#include "container.hpp"

#include <random>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>
#include <gtest/gtest.h>

static std::vector<uint8_t> bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

// system zlib: inflate a zlib-wrapped stream (wbits = 15, i.e. WITH header)
static std::vector<uint8_t> zlib_inflate(const std::vector<uint8_t>& zlib_data) {
    z_stream strm = {};
    if (inflateInit(&strm) != Z_OK) throw std::runtime_error("inflateInit failed");
    strm.next_in = const_cast<Bytef*>(zlib_data.data());
    strm.avail_in = static_cast<uInt>(zlib_data.size());
    std::vector<uint8_t> out;
    unsigned char buf[4096];
    int ret;
    do {
        strm.next_out = buf;
        strm.avail_out = sizeof(buf);
        ret = inflate(&strm, Z_NO_FLUSH);
        out.insert(out.end(), buf, buf + (sizeof(buf) - strm.avail_out));
    } while (ret == Z_OK);
    inflateEnd(&strm);
    if (ret != Z_STREAM_END) throw std::runtime_error(std::string("inflate: ") + (strm.msg ? strm.msg : "?"));
    return out;
}

// system zlib: deflate to a zlib-wrapped stream (wbits = 15)
static std::vector<uint8_t> zlib_deflate(const std::vector<uint8_t>& raw, int level = 6) {
    z_stream strm = {};
    if (deflateInit(&strm, level) != Z_OK) throw std::runtime_error("deflateInit failed");
    strm.next_in = const_cast<Bytef*>(raw.data());
    strm.avail_in = static_cast<uInt>(raw.size());
    std::vector<uint8_t> out;
    unsigned char buf[4096];
    int ret;
    do {
        strm.next_out = buf;
        strm.avail_out = sizeof(buf);
        ret = deflate(&strm, Z_FINISH);
        out.insert(out.end(), buf, buf + (sizeof(buf) - strm.avail_out));
    } while (ret != Z_STREAM_END);
    deflateEnd(&strm);
    return out;
}

// our compress -> our decompress
static void expectSelfRoundTrip(const std::vector<uint8_t>& input) {
    auto z = zlib::compress(input.data(), input.size());
    auto recovered = zlib::decompress(z.data(), z.size());
    EXPECT_EQ(recovered, input) << "self round-trip failed on " << input.size() << " bytes";
}

// our compress -> system zlib decompress (we produce valid zlib streams)
static void expectZlibAcceptsOurs(const std::vector<uint8_t>& input) {
    auto z = zlib::compress(input.data(), input.size());
    auto recovered = zlib_inflate(z);
    EXPECT_EQ(recovered, input) << "zlib rejected our output (" << input.size() << " bytes)";
}

// system zlib compress -> our decompress (we accept valid zlib streams)
static void expectOursAcceptsZlib(const std::vector<uint8_t>& input) {
    auto z = zlib_deflate(input);
    auto recovered = zlib::decompress(z.data(), z.size());
    EXPECT_EQ(recovered, input) << "we rejected zlib's output (" << input.size() << " bytes)";
}

TEST(ZlibContainer, HeaderBytes) {
    auto z = zlib::compress(nullptr, 0);
    // 2-byte header + DEFLATE + 4-byte Adler-32. Even empty input keeps the
    // standard 0x78 0x9c zlib header.
    ASSERT_GE(z.size(), 6u);
    EXPECT_EQ(z[0], 0x78);
    EXPECT_EQ(z[1], 0x9c);
    // Adler-32 of empty data is 1 (s1=1, s2=0) -> 0x00000001, big-endian.
    EXPECT_EQ(z[z.size() - 4], 0x00);
    EXPECT_EQ(z[z.size() - 3], 0x00);
    EXPECT_EQ(z[z.size() - 2], 0x00);
    EXPECT_EQ(z[z.size() - 1], 0x01);
}

TEST(ZlibContainer, AdlerOfKnownData) {
    // "Wikipedia" -> Adler-32 0x11E60398 (a well-known test vector).
    auto v = bytes("Wikipedia");
    EXPECT_EQ(zlib::adler32(v.data(), v.size()), 0x11E60398u);
}

TEST(ZlibContainer, SelfRoundTrip_Empty) { expectSelfRoundTrip({}); }
TEST(ZlibContainer, SelfRoundTrip_SingleByte) { expectSelfRoundTrip(bytes("x")); }
TEST(ZlibContainer, SelfRoundTrip_Literals) { expectSelfRoundTrip(bytes("abcdef")); }
TEST(ZlibContainer, SelfRoundTrip_Repeated) {
    std::string s = "the quick brown fox jumps over the lazy dog. ";
    std::string t;
    for (int i = 0; i < 200; i++) t += s;
    expectSelfRoundTrip(bytes(t));
}
TEST(ZlibContainer, SelfRoundTrip_BigInput) {
    // > 32 KB: exercises the LZ77 window slide AND a single dynamic block.
    std::vector<uint8_t> v;
    for (size_t i = 0; i < 60000; i++) v.push_back(static_cast<uint8_t>(i % 256));
    expectSelfRoundTrip(v);
}
TEST(ZlibContainer, SelfRoundTrip_Incompressible) {
    // random data: should be emitted as a stored block, still round-trips.
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> d(0, 255);
    std::vector<uint8_t> v(2000);
    for (auto& b : v) b = static_cast<uint8_t>(d(rng));
    expectSelfRoundTrip(v);
}

TEST(ZlibContainer, StoredBeatsHuffmanForRandom) {
    // random input should expand only slightly (stored), not blow up via Huffman
    std::mt19937 rng(7);
    std::uniform_int_distribution<int> d(0, 255);
    std::vector<uint8_t> v(5000);  // <= 65535 so a single stored block is viable
    for (auto& b : v) b = static_cast<uint8_t>(d(rng));
    auto z = zlib::compress(v.data(), v.size());
    // stored block overhead is ~11 bytes (2 zlib hdr + 5 stored + 4 adler)
    EXPECT_LE(z.size(), v.size() + 20)
        << "random data expanded too much; stored block wasn't chosen?";
    EXPECT_EQ(zlib_inflate(z), v);
}

TEST(ZlibContainer, Interop_ZlibAcceptsOurs) {
    std::string s = "the quick brown fox jumps over the lazy dog. ";
    std::string t;
    for (int i = 0; i < 100; i++) t += s;
    expectZlibAcceptsOurs(bytes(t));
    expectZlibAcceptsOurs(bytes("abcdef"));
    expectZlibAcceptsOurs({});
}

TEST(ZlibContainer, Interop_OursAcceptsZlib) {
    std::string s = "pack my box with five dozen liquor jugs. ";
    std::string t;
    for (int i = 0; i < 100; i++) t += s;
    expectOursAcceptsZlib(bytes(t));
    expectOursAcceptsZlib(bytes("abcdef"));
    expectOursAcceptsZlib({});
}

TEST(ZlibContainer, RejectsBadHeader) {
    std::vector<uint8_t> bad = {0x78, 0x9c, 0x00, 0x00, 0x00, 0x01};  // valid-looking but empty deflate
    // tamper the CM byte -> CM != 8
    std::vector<uint8_t> notdeflate = bad;
    notdeflate[0] = 0x18;  // CM = 8? 0x18 & 0x0f = 8 ... use 0x77 -> CM=7
    notdeflate[0] = 0x77;
    EXPECT_THROW(zlib::decompress(notdeflate.data(), notdeflate.size()), std::runtime_error);

    // tamper the check bits
    std::vector<uint8_t> badcheck = bad;
    badcheck[1] ^= 0x01;
    EXPECT_THROW(zlib::decompress(badcheck.data(), badcheck.size()), std::runtime_error);

    // too short
    std::vector<uint8_t> tooshort = {0x78, 0x9c, 0x00};
    EXPECT_THROW(zlib::decompress(tooshort.data(), tooshort.size()), std::runtime_error);
}

TEST(ZlibContainer, RejectsCorruptChecksum) {
    auto v = bytes("the quick brown fox jumps over the lazy dog. ");
    auto z = zlib::compress(v.data(), v.size());
    z.back() ^= 0xFF;  // flip the last Adler-32 byte
    EXPECT_THROW(zlib::decompress(z.data(), z.size()), std::runtime_error);
}
