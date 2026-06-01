#pragma once
#include <cstdint>
#include <vector>

uint32_t fnv1a(const uint8_t* data, size_t count);
uint32_t fnv1a(const std::vector<uint8_t>& data, size_t offset, size_t length);
