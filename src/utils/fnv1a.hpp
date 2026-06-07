#pragma once
#include <cstdint>
#include <vector>

constexpr uint32_t FNV_OFFSET_BASIS = 0xcbf29ce484222325;
constexpr uint32_t FNV_PRIME = 0x100000001b3;

uint32_t fnv1a(const uint8_t* data, size_t count);
uint32_t fnv1a(const std::vector<uint8_t>& data, size_t offset, size_t length);

