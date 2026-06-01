#include <cstddef>
#include <cstdint>
#include <vector>
#include "fnv1a.hpp"

constexpr uint32_t FNV_OFFSET_BASIS = 0xcbf29ce484222325;
constexpr uint32_t FNV_PRIME = 0x100000001b3;


/**
 * fnv1a hash, given an array of integers and the number of them to hash
 */
uint32_t fnv1a(const uint8_t* data, size_t length) {
	uint32_t hash = FNV_OFFSET_BASIS;

	for (int i = 0; i < length; i++) {
		hash = hash ^ data[i];
		hash = hash * FNV_PRIME;
	}

	return hash;
}

// overload for vectors with offset from start and the length
uint32_t fnv1a(const std::vector<uint8_t>& data, size_t offset, size_t length) {
    return fnv1a(data.data() + offset, length);
}
