#include "convert/recipe.h"

#include "convert/half_float.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include <span>
#include <stdexcept>
#include <system_error>

namespace sinter::convert {

namespace fs = std::filesystem;

namespace {

static_assert(std::endian::native == std::endian::little, "recipes, originals and ONNX files are little-endian");

constexpr char kMagic[8] = {'S', 'N', 'T', 'R', 'C', 'P', '0', '1'};
constexpr std::size_t kMaxRank = 8;

std::string nameOf(const fs::path& path)
{
    const auto name = path.filename().u8string();
    return std::string(name.begin(), name.end());
}

std::vector<std::byte> readFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error("cannot open " + nameOf(path));
    std::vector<std::byte> bytes(std::size_t(in.tellg()));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!in) throw std::runtime_error("cannot read " + nameOf(path));
    return bytes;
}

Digest hashOf(std::span<const std::byte> bytes)
{
    Sha256 hash;
    hash.add(bytes);
    return hash.finish();
}

// Reads the recipe front to back, never past its end.
class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) : rest_(bytes) {}

    std::span<const std::byte> take(std::uint64_t count)
    {
        if (count > rest_.size()) throw std::runtime_error("the recipe is damaged");
        const auto taken = rest_.first(std::size_t(count));
        rest_ = rest_.subspan(std::size_t(count));
        return taken;
    }

    template <class T>
    T number()
    {
        T value;
        std::memcpy(&value, take(sizeof(T)).data(), sizeof(T));
        return value;
    }

    // A plain file name: a recipe must not be able to reach other folders.
    std::string fileName()
    {
        const auto bytes = take(number<std::uint16_t>());
        std::string name(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (name.empty() || name.find_first_of("/\\:") != std::string::npos || name == "." || name == "..")
            throw std::runtime_error("the recipe is damaged");
        return name;
    }

    Digest digest()
    {
        Digest digest;
        std::ranges::copy(take(digest.size()), digest.begin());
        return digest;
    }

    bool atEnd() const { return rest_.empty(); }

private:
    std::span<const std::byte> rest_;
};

Weight readWeight(Reader& in)
{
    Weight weight;
    weight.offset = in.number<std::uint64_t>();
    weight.scale = in.number<float>();
    const std::size_t rank = in.number<std::uint8_t>();
    if (rank == 0 || rank > kMaxRank) throw std::runtime_error("the recipe is damaged");
    for (std::size_t i = 0; i < rank; ++i) weight.dims.push_back(in.number<std::uint32_t>());
    for (std::size_t i = 0; i < rank; ++i) weight.strides.push_back(in.number<std::uint32_t>());
    return weight;
}

// Whether every value of `weight` lies inside a file of `size` bytes.
bool fits(const Weight& weight, std::uint64_t size)
{
    std::uint64_t last = 0, count = 1;  // in 16-bit values
    for (std::size_t i = 0; i < weight.dims.size(); ++i) {
        const std::uint64_t dim = weight.dims[i];
        if (dim == 0 || count > size / dim) return false;
        count *= dim;
        const std::uint64_t reach = (dim - 1) * weight.strides[i];  // both below 2^32
        if (reach > size) return false;
        last += reach;
    }
    return weight.offset <= size && last < (size - weight.offset) / 2;
}

void appendWeight(const Weight& weight, std::span<const std::byte> original, std::vector<float>& out)
{
    const std::size_t rank = weight.dims.size();
    const std::size_t inner = weight.dims[rank - 1], innerStride = weight.strides[rank - 1];
    const std::byte* const base = original.data() + weight.offset;
    std::vector<std::uint32_t> at(rank, 0);
    for (;;) {
        std::size_t row = 0;
        for (std::size_t i = 0; i + 1 < rank; ++i) row += std::size_t(at[i]) * weight.strides[i];
        for (std::size_t i = 0; i < inner; ++i) {
            std::uint16_t half;
            std::memcpy(&half, base + 2 * (row + i * innerStride), sizeof half);
            out.push_back(halfToFloat(half) * weight.scale);
        }
        std::size_t axis = rank - 1;  // step the outer dimensions, last one first
        while (axis > 0 && ++at[axis - 1] == weight.dims[axis - 1]) at[--axis] = 0;
        if (axis == 0) return;
    }
}

// The file being written, under a temporary name until it is known to be right.
class PartFile {
public:
    explicit PartFile(fs::path target) : target_(std::move(target)), part_(target_)
    {
        part_ += ".part";
        out_.open(part_, std::ios::binary | std::ios::trunc);
        if (!out_) throw std::runtime_error("cannot write " + nameOf(target_));
    }

    ~PartFile()
    {
        out_.close();
        std::error_code ignored;
        fs::remove(part_, ignored);  // already renamed when all went well
    }

    void write(std::span<const std::byte> bytes)
    {
        hash_.add(bytes);
        out_.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        if (!out_) throw std::runtime_error("cannot write " + nameOf(target_) + " (is the disk full?)");
    }

    void keepIf(const Digest& expected)
    {
        out_.close();
        if (!out_) throw std::runtime_error("cannot write " + nameOf(target_) + " (is the disk full?)");
        if (hash_.finish() != expected) throw std::runtime_error(nameOf(target_) + " came out wrong");
        fs::rename(part_, target_);
    }

private:
    fs::path target_, part_;
    std::ofstream out_;
    Sha256 hash_;
};

fs::path inDir(const fs::path& dir, const std::string& name)
{
    return dir / fs::path(std::u8string(name.begin(), name.end()));
}

}  // namespace

Recipe loadRecipe(const fs::path& file)
{
    const std::vector<std::byte> bytes = readFile(file);
    Reader in(bytes);
    if (std::memcmp(in.take(sizeof kMagic).data(), kMagic, sizeof kMagic) != 0)
        throw std::runtime_error(nameOf(file) + " is not a recipe this version can read");

    Recipe recipe;
    for (auto left = in.number<std::uint32_t>(); left > 0; --left) {
        Network network;
        network.original = in.fileName();
        network.originalSize = in.number<std::uint64_t>();
        network.originalHash = in.digest();
        network.output = in.fileName();
        network.outputHash = in.digest();
        recipe.networks.push_back(std::move(network));
    }
    for (auto left = in.number<std::uint32_t>(); left > 0; --left) {
        const auto kind = in.number<std::uint8_t>();
        if (kind == 0) {
            const auto literal = in.take(in.number<std::uint64_t>());
            recipe.pieces.push_back(Literal{{literal.begin(), literal.end()}});
        } else if (kind == 1) {
            recipe.pieces.push_back(readWeight(in));
        } else {
            throw std::runtime_error("the recipe is damaged");
        }
    }
    if (!in.atEnd()) throw std::runtime_error("the recipe is damaged");
    return recipe;
}

Outcome convertNetwork(const Recipe& recipe, const Network& network, const fs::path& originalsDir, const fs::path& outputDir)
{
    const fs::path target = inDir(outputDir, network.output);
    if (fs::exists(target) && hashOf(readFile(target)) == network.outputHash) return Outcome::alreadyThere;

    const std::vector<std::byte> original = readFile(inDir(originalsDir, network.original));
    if (original.size() != network.originalSize || hashOf(original) != network.originalHash)
        throw std::runtime_error(network.original + " is not the original file (a broken download?)");

    fs::create_directories(outputDir);
    PartFile out(target);
    std::vector<float> values;
    for (const Piece& piece : recipe.pieces) {
        if (const auto* literal = std::get_if<Literal>(&piece)) {
            out.write(literal->bytes);
            continue;
        }
        const Weight& weight = std::get<Weight>(piece);
        if (!fits(weight, original.size())) throw std::runtime_error("the recipe is damaged");
        values.clear();
        appendWeight(weight, original, values);
        out.write(std::as_bytes(std::span(values)));
    }
    out.keepIf(network.outputHash);
    return Outcome::converted;
}

}  // namespace sinter::convert
