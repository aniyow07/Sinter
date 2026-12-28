#pragma once

#include <array>
#include <cstddef>
#include <span>

namespace sinter::convert {

using Digest = std::array<std::byte, 32>;

// SHA-256 of data that arrives in pieces. Throws std::runtime_error if Windows refuses.
class Sha256 {
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    void add(std::span<const std::byte> data);
    Digest finish();  // once, at the end

private:
    void* hash_ = nullptr;
};

}  // namespace sinter::convert
