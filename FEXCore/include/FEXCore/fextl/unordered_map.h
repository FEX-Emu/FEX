// SPDX-License-Identifier: MIT
#pragma once
#include <FEXCore/fextl/allocator.h>

#include <unordered_map>

namespace fextl {

struct StringHasher {
  using is_transparent = void;

  // Allow hashing of char* without string allocation
  [[nodiscard]] size_t operator()(const std::string_view sv) const noexcept {
    return std::hash<std::string_view> {}(sv);
  }
};

template<class Key, class T, class Hash = std::hash<Key>, class KeyEqual = std::equal_to<>, class Allocator = fextl::FEXAlloc<std::pair<const Key, T>>>
using unordered_map = std::unordered_map<Key, T, Hash, KeyEqual, Allocator>;

template<class Key, class T, class Hash = std::hash<Key>, class KeyEqual = std::equal_to<Key>, class Allocator = fextl::FEXAlloc<std::pair<const Key, T>>>
using unordered_multimap = std::unordered_multimap<Key, T, Hash, KeyEqual, Allocator>;
} // namespace fextl
