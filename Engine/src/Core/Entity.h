#pragma once
#include <cstdint>
#include <functional>
#include <limits>
namespace nova::core {
struct Entity {
 static constexpr std::uint32_t InvalidIndex=std::numeric_limits<std::uint32_t>::max();
 std::uint32_t index=InvalidIndex, generation=0;
 constexpr explicit operator bool() const noexcept { return index!=InvalidIndex && generation!=0; }
 friend constexpr bool operator==(Entity a,Entity b) noexcept { return a.index==b.index && a.generation==b.generation; }
 friend constexpr bool operator!=(Entity a,Entity b) noexcept { return !(a==b); }
};
struct EntityHash {
 std::size_t operator()(Entity e) const noexcept {
  const std::uint64_t key=(static_cast<std::uint64_t>(e.generation)<<32U)|e.index;
  return std::hash<std::uint64_t>{}(key);
 }
};
}