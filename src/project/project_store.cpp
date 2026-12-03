#include "project/project_store.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <fstream>
#include <iterator>

namespace sinter::project {

namespace fs = std::filesystem;

namespace {

constexpr const char* kExtension = ".sinter";
constexpr std::uintmax_t kMaxFileBytes = 4 * 1024 * 1024;  // a real project is a few kB

std::string utf8(const fs::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path fromUtf8(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

juce::String toJuce(const std::string& s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

// A file name Windows accepts, whatever the project is called.
std::string fileStem(const std::string& name)
{
    juce::String s = juce::File::createLegalFileName(toJuce(name).trim()).trim().trimCharactersAtEnd(". ").substring(0, 80);
    s = s.trimCharactersAtEnd(". ");
    if (s.isEmpty()) return "Project";
    // Device names (CON, COM1, ...) cannot be file names.
    const juce::String base = s.upToFirstOccurrenceOf(".", false, false).trim().toUpperCase();
    const bool numbered = base.length() == 4 && (base.startsWith("COM") || base.startsWith("LPT"));
    if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL" || numbered) s = "_" + s;
    return s.toStdString();
}

std::string plain(std::string_view name)
{
    std::string s = trimmed(name);
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

}  // namespace

std::string trimmed(std::string_view name)
{
    const auto first = name.find_first_not_of(" \t");
    return first == std::string_view::npos ? std::string() : std::string(name.substr(first, name.find_last_not_of(" \t") - first + 1));
}

bool sameName(std::string_view a, std::string_view b) { return plain(a) == plain(b); }
bool nameContains(std::string_view name, std::string_view search) { return plain(name).find(plain(search)) != std::string::npos; }

fs::path ProjectStore::defaultFolder()
{
    const auto folder = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Sinter");
    return fromUtf8(folder.getFullPathName().toStdString());
}

bool ProjectStore::moveToRecycleBin(const fs::path& file)
{
    return juce::File(toJuce(utf8(file))).moveToTrash();
}

ProjectStore::ProjectStore(fs::path folder, TrashFunction trash) : folder_(std::move(folder)), trash_(std::move(trash)) {}

std::vector<ProjectStore::Entry> ProjectStore::list() const
{
    std::vector<Entry> entries;
    std::error_code ec;
    for (fs::directory_iterator it(folder_, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fileError;
        if (!it->is_regular_file(fileError) || it->path().extension() != kExtension) continue;
        Entry e;
        e.file = it->path();
        e.changed = it->last_write_time(fileError);
        e.name = utf8(e.file.stem());
        if (const auto project = load(e.file, e.error)) {
            e.name = project->name;
            e.parts = static_cast<int>(std::count_if(project->slots.begin(), project->slots.end(),
                                                     [](const Slot& s) { return !s.song.hash.empty(); }));
        }
        entries.push_back(std::move(e));
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.changed > b.changed; });
    return entries;
}

fs::path ProjectStore::freeFile(const std::string& name, const fs::path& own) const
{
    const std::string stem = fileStem(name);
    for (int i = 1;; ++i) {
        fs::path file = folder_ / fromUtf8(stem + (i == 1 ? "" : " " + std::to_string(i)) + kExtension);
        std::error_code ec;
        if (file == own || !fs::exists(file, ec)) return file;
    }
}

std::optional<fs::path> ProjectStore::create(const Project& project, std::string& error)
{
    std::error_code ec;
    fs::create_directories(folder_, ec);
    if (ec) {
        error = "Could not create the folder " + utf8(folder_);
        return std::nullopt;
    }
    const fs::path file = freeFile(project.name);
    if (!save(file, project, error)) return std::nullopt;
    return file;
}

std::optional<Project> ProjectStore::load(const fs::path& file, std::string& error) const
{
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || !in) {
        error = "The project file could not be read.";
        return std::nullopt;
    }
    if (size > kMaxFileBytes) {
        error = "This is not a Sinter project file.";
        return std::nullopt;
    }
    const std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto project = fromJson(json, error);
    if (project && project->name.empty()) project->name = utf8(file.stem());
    return project;
}

bool ProjectStore::save(const fs::path& file, const Project& project, std::string& error)
{
    // Written beside the project first, then put in its place in one step.
    fs::path part = file;
    part += ".part";
    std::error_code ec;
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        const std::string json = toJson(project);
        out.write(json.data(), static_cast<std::streamsize>(json.size()));
        out.close();
        if (!out) {
            fs::remove(part, ec);
            error = "The project could not be saved to " + utf8(file);
            return false;
        }
    }
    fs::rename(part, file, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(part, ignored);
        error = "The project could not be saved to " + utf8(file);
        return false;
    }
    return true;
}

std::optional<fs::path> ProjectStore::rename(const fs::path& file, const std::string& name, std::string& error)
{
    auto project = load(file, error);
    if (!project) return std::nullopt;
    const std::string before = project->name;
    project->name = name;
    if (!save(file, *project, error)) return std::nullopt;
    const fs::path target = freeFile(name, file);
    std::error_code ec;
    if (target != file) fs::rename(file, target, ec);
    if (ec) {
        project->name = before;
        std::string ignored;
        save(file, *project, ignored);
        error = "The project file could not be renamed.";
        return std::nullopt;
    }
    return target;
}

bool ProjectStore::remove(const fs::path& file, std::string& error)
{
    if (trash_(file)) return true;
    error = "The project could not be moved to the recycle bin.";
    return false;
}

}  // namespace sinter::project
