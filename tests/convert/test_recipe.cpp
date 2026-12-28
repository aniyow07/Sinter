#include "convert/half_float.h"
#include "convert/recipe.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>

using namespace sinter::convert;
namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<std::byte>;

template <class T>
void put(Bytes& to, T value)
{
    const auto bytes = std::as_bytes(std::span(&value, 1));
    to.insert(to.end(), bytes.begin(), bytes.end());
}

void putText(Bytes& to, const std::string& text)
{
    const auto bytes = std::as_bytes(std::span(text));
    to.insert(to.end(), bytes.begin(), bytes.end());
}

void putName(Bytes& to, const std::string& name)
{
    put(to, std::uint16_t(name.size()));
    putText(to, name);
}

void putDigest(Bytes& to, const Bytes& of)
{
    Sha256 hash;
    hash.add(of);
    for (const std::byte b : hash.finish()) to.push_back(b);
}

void write(const fs::path& file, const Bytes& bytes)
{
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

Bytes read(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    Bytes bytes;
    putText(bytes, text);
    return bytes;
}

// An original of 2 junk bytes and a 2x3 matrix 1..6 in 16 bits; the network is "head", the matrix
// turned on its side and doubled, "tail".
struct Fixture {
    fs::path dir = fs::temp_directory_path() / "sinter_test_convert";
    Bytes original, expected;

    Fixture()
    {
        fs::remove_all(dir);
        fs::create_directories(dir / "in");
        put(original, std::uint16_t(0xffff));
        for (const int half : {0x3c00, 0x4000, 0x4200, 0x4400, 0x4500, 0x4600}) put(original, std::uint16_t(half));
        write(dir / "in" / "original.th", original);
        putText(expected, "head");
        for (const float value : {2.f, 8.f, 4.f, 10.f, 6.f, 12.f}) put(expected, value);
        putText(expected, "tail");
    }
    ~Fixture() { fs::remove_all(dir); }

    Bytes recipe(std::uint64_t offset = 2, const std::string& output = "network.onnx") const
    {
        Bytes r;
        putText(r, "SNTRCP01");
        put(r, std::uint32_t(1));
        putName(r, "original.th");
        put(r, std::uint64_t(original.size()));
        putDigest(r, original);
        putName(r, output);
        putDigest(r, expected);
        put(r, std::uint32_t(3));
        put(r, std::uint8_t(0));
        put(r, std::uint64_t(4));
        putText(r, "head");
        put(r, std::uint8_t(1));
        put(r, offset);
        put(r, 2.0f);
        put(r, std::uint8_t(2));
        for (const std::uint32_t n : {3u, 2u, 1u, 3u}) put(r, n);  // dims, then strides
        put(r, std::uint8_t(0));
        put(r, std::uint64_t(4));
        putText(r, "tail");
        return r;
    }

    Outcome convert(const Bytes& recipeBytes) const
    {
        write(dir / "test.recipe", recipeBytes);
        const Recipe recipe = loadRecipe(dir / "test.recipe");
        return convertNetwork(recipe, recipe.networks.at(0), dir / "in", dir / "out");
    }

    bool nothingWritten() const { return !fs::exists(dir / "out") || fs::is_empty(dir / "out"); }
};

}  // namespace

TEST_CASE("half floats become the same number in 32 bits")
{
    CHECK(halfToFloat(0x3c00) == 1.0f);
    CHECK(halfToFloat(0xc500) == -5.0f);
    CHECK(halfToFloat(0x7bff) == 65504.0f);
    CHECK(halfToFloat(0x0001) == std::ldexp(1.0f, -24));
    CHECK(halfToFloat(0x83ff) == -std::ldexp(1023.0f, -24));
    CHECK(halfToFloat(0x8000) == 0.0f);
    CHECK(std::signbit(halfToFloat(0x8000)));
    CHECK(halfToFloat(0x7c00) == std::numeric_limits<float>::infinity());
    CHECK(std::isnan(halfToFloat(0x7e00)));
}

TEST_CASE("a recipe makes the network, and leaves a finished one alone")
{
    const Fixture f;
    CHECK(f.convert(f.recipe()) == Outcome::converted);
    CHECK(read(f.dir / "out" / "network.onnx") == f.expected);
    CHECK_FALSE(fs::exists(f.dir / "out" / "network.onnx.part"));
    CHECK(f.convert(f.recipe()) == Outcome::alreadyThere);

    write(f.dir / "out" / "network.onnx", {});  // a broken one is made again
    CHECK(f.convert(f.recipe()) == Outcome::converted);
    CHECK(read(f.dir / "out" / "network.onnx") == f.expected);
}

TEST_CASE("a wrong or missing original is refused")
{
    Fixture f;
    Bytes changed = f.original;
    changed.back() ^= std::byte(1);
    write(f.dir / "in" / "original.th", changed);
    CHECK_THROWS_AS(f.convert(f.recipe()), std::runtime_error);
    changed.pop_back();
    write(f.dir / "in" / "original.th", changed);
    CHECK_THROWS_AS(f.convert(f.recipe()), std::runtime_error);
    fs::remove(f.dir / "in" / "original.th");
    CHECK_THROWS_AS(f.convert(f.recipe()), std::runtime_error);
    CHECK(f.nothingWritten());
}

TEST_CASE("a network that comes out wrong is not kept")
{
    const Fixture f;
    CHECK_THROWS_AS(f.convert(f.recipe(0)), std::runtime_error);  // reads the junk too
    CHECK(f.nothingWritten());
}

TEST_CASE("a damaged recipe is refused")
{
    const Fixture f;
    const Bytes good = f.recipe();
    for (std::size_t size = 0; size < good.size(); ++size)
        CHECK_THROWS_AS(f.convert(Bytes(good.begin(), good.begin() + std::ptrdiff_t(size))), std::runtime_error);
    CHECK_THROWS_AS(f.convert(f.recipe(4)), std::runtime_error);  // one value past the end
    CHECK_THROWS_AS(f.convert(f.recipe(~0ull)), std::runtime_error);
    CHECK_THROWS_AS(f.convert(f.recipe(2, "../network.onnx")), std::runtime_error);
    CHECK(f.nothingWritten());
}
