#include "convert/sha256.h"

#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <stdexcept>

namespace sinter::convert {

namespace {

void check(NTSTATUS status)
{
    if (status < 0) throw std::runtime_error("Windows could not compute a SHA-256");
}

}  // namespace

Sha256::Sha256()
{
    check(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash_, nullptr, 0, nullptr, 0, 0));
}

Sha256::~Sha256()
{
    if (hash_) BCryptDestroyHash(hash_);
}

void Sha256::add(std::span<const std::byte> data)
{
    while (!data.empty()) {
        const auto part = data.first(std::min<std::size_t>(data.size(), std::size_t(1) << 30));
        check(BCryptHashData(hash_, reinterpret_cast<PUCHAR>(const_cast<std::byte*>(part.data())), ULONG(part.size()), 0));
        data = data.subspan(part.size());
    }
}

Digest Sha256::finish()
{
    Digest digest;
    check(BCryptFinishHash(hash_, reinterpret_cast<PUCHAR>(digest.data()), ULONG(digest.size()), 0));
    return digest;
}

}  // namespace sinter::convert
