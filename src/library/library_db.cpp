#include "library/library_db.h"

#include <sqlite3.h>

#include <ctime>
#include <stdexcept>

namespace sinter::library {

namespace {

// Schema changes: add a step here and bump kSchemaVersion. Never edit a released step.
const char* const kMigrations[] = {
    // 1: songs, stems, model versions (beats, sections, features, overrides come with their tasks)
    R"sql(
    CREATE TABLE songs (
        id          INTEGER PRIMARY KEY,
        hash        TEXT    NOT NULL UNIQUE,
        path        TEXT    NOT NULL,
        file_size   INTEGER NOT NULL,
        file_time   INTEGER NOT NULL,
        title       TEXT    NOT NULL,
        duration    REAL    NOT NULL,
        added_at    INTEGER NOT NULL
    );
    CREATE INDEX songs_by_path ON songs (path);
    CREATE TABLE model_versions (
        id   INTEGER PRIMARY KEY,
        name TEXT NOT NULL UNIQUE
    );
    CREATE TABLE stems (
        song_id          INTEGER NOT NULL REFERENCES songs (id) ON DELETE CASCADE,
        type             TEXT    NOT NULL,
        file             TEXT    NOT NULL,
        gain             REAL    NOT NULL,
        model_version_id INTEGER NOT NULL REFERENCES model_versions (id),
        PRIMARY KEY (song_id, type)
    );
    )sql",
};
static_assert(std::size(kMigrations) == LibraryDb::kSchemaVersion);

// A prepared statement, finalized on scope exit.
class Statement {
public:
    Statement(sqlite3* db, const char* sql) : db_(db)
    {
        if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK) fail("prepare");
    }
    ~Statement() { sqlite3_finalize(stmt_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    Statement& bind(int i, std::int64_t v) { check(sqlite3_bind_int64(stmt_, i, v)); return *this; }
    Statement& bind(int i, double v) { check(sqlite3_bind_double(stmt_, i, v)); return *this; }
    Statement& bind(int i, const std::string& v)
    {
        check(sqlite3_bind_text(stmt_, i, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT));
        return *this;
    }

    // True while there is a row to read.
    bool step()
    {
        const int rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW) return true;
        if (rc != SQLITE_DONE) fail("step");
        return false;
    }

    std::int64_t integer(int col) const { return sqlite3_column_int64(stmt_, col); }
    double real(int col) const { return sqlite3_column_double(stmt_, col); }
    std::string text(int col) const
    {
        const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, col));
        return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(stmt_, col))) : std::string();
    }

private:
    void check(int rc) const
    {
        if (rc != SQLITE_OK) fail("bind");
    }
    [[noreturn]] void fail(const char* what) const
    {
        throw std::runtime_error(std::string("library database (") + what + "): " + sqlite3_errmsg(db_));
    }

    sqlite3* db_;
    sqlite3_stmt* stmt_ = nullptr;
};

void exec(sqlite3* db, const char* sql)
{
    char* message = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &message) != SQLITE_OK) {
        const std::string text = message ? message : "unknown error";
        sqlite3_free(message);
        throw std::runtime_error("library database: " + text);
    }
}

const char* const kSongColumns = "id, hash, path, file_size, file_time, title, duration";

SongRecord readSong(const Statement& s)
{
    SongRecord r;
    r.id = s.integer(0);
    r.hash = s.text(1);
    r.path = s.text(2);
    r.fileSize = s.integer(3);
    r.fileTime = s.integer(4);
    r.title = s.text(5);
    r.durationSeconds = s.real(6);
    return r;
}

}  // namespace

struct LibraryDb::Impl {
    sqlite3* db = nullptr;
    ~Impl() { sqlite3_close(db); }
};

std::unique_ptr<LibraryDb> LibraryDb::open(const std::filesystem::path& file, std::string& error)
{
    error.clear();
    try {
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        auto impl = std::make_unique<Impl>();
        const auto utf8 = file.u8string();
        if (sqlite3_open_v2(reinterpret_cast<const char*>(utf8.c_str()), &impl->db,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
            throw std::runtime_error("cannot open " + file.string() + ": " + sqlite3_errmsg(impl->db));
        sqlite3_busy_timeout(impl->db, 2000);
        exec(impl->db, "PRAGMA foreign_keys = ON; PRAGMA journal_mode = WAL;");

        std::unique_ptr<LibraryDb> result(new LibraryDb(std::move(impl)));
        const int version = result->schemaVersion();
        if (version > kSchemaVersion)
            throw std::runtime_error("the library was made by a newer Sinter (schema " + std::to_string(version) + ")");
        for (int v = version; v < kSchemaVersion; ++v) {
            exec(result->impl_->db, "BEGIN");
            try {
                exec(result->impl_->db, kMigrations[v]);
                exec(result->impl_->db, ("PRAGMA user_version = " + std::to_string(v + 1)).c_str());
                exec(result->impl_->db, "COMMIT");
            } catch (...) {
                sqlite3_exec(result->impl_->db, "ROLLBACK", nullptr, nullptr, nullptr);
                throw;
            }
        }
        return result;
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

LibraryDb::LibraryDb(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
LibraryDb::~LibraryDb() = default;

int LibraryDb::schemaVersion() const
{
    Statement s(impl_->db, "PRAGMA user_version");
    return s.step() ? static_cast<int>(s.integer(0)) : 0;
}

std::optional<SongRecord> LibraryDb::findByHash(const std::string& hash) const
{
    Statement s(impl_->db, (std::string("SELECT ") + kSongColumns + " FROM songs WHERE hash = ?").c_str());
    s.bind(1, hash);
    if (!s.step()) return std::nullopt;
    return readSong(s);
}

std::optional<SongRecord> LibraryDb::findByFile(const std::string& path, std::int64_t size, std::int64_t time) const
{
    Statement s(impl_->db, (std::string("SELECT ") + kSongColumns +
                            " FROM songs WHERE path = ? AND file_size = ? AND file_time = ?").c_str());
    s.bind(1, path).bind(2, size).bind(3, time);
    if (!s.step()) return std::nullopt;
    return readSong(s);
}

std::vector<SongRecord> LibraryDb::allSongs() const
{
    Statement s(impl_->db, (std::string("SELECT ") + kSongColumns + " FROM songs ORDER BY added_at, id").c_str());
    std::vector<SongRecord> songs;
    while (s.step()) songs.push_back(readSong(s));
    return songs;
}

std::int64_t LibraryDb::saveSong(const SongRecord& song)
{
    Statement s(impl_->db, R"sql(
        INSERT INTO songs (hash, path, file_size, file_time, title, duration, added_at)
        VALUES (?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (hash) DO UPDATE SET
            path = excluded.path, file_size = excluded.file_size, file_time = excluded.file_time,
            title = excluded.title, duration = excluded.duration
        RETURNING id)sql");
    s.bind(1, song.hash).bind(2, song.path).bind(3, song.fileSize).bind(4, song.fileTime);
    s.bind(5, song.title).bind(6, song.durationSeconds).bind(7, static_cast<std::int64_t>(std::time(nullptr)));
    if (!s.step()) throw std::runtime_error("library database: saving a song returned no id");
    const std::int64_t id = s.integer(0);
    while (s.step()) {}
    return id;
}

void LibraryDb::setStems(std::int64_t songId, const std::vector<StemRecord>& stems)
{
    exec(impl_->db, "BEGIN");
    try {
        Statement remove(impl_->db, "DELETE FROM stems WHERE song_id = ?");
        remove.bind(1, songId);
        remove.step();
        for (const auto& stem : stems) {
            Statement version(impl_->db,
                              "INSERT INTO model_versions (name) VALUES (?) ON CONFLICT (name) DO UPDATE SET name = name "
                              "RETURNING id");
            version.bind(1, stem.modelVersion);
            if (!version.step()) throw std::runtime_error("library database: no model version id");
            const std::int64_t versionId = version.integer(0);
            while (version.step()) {}

            Statement insert(impl_->db,
                             "INSERT INTO stems (song_id, type, file, gain, model_version_id) VALUES (?, ?, ?, ?, ?)");
            insert.bind(1, songId).bind(2, stem.type).bind(3, stem.file);
            insert.bind(4, static_cast<double>(stem.gain)).bind(5, versionId);
            insert.step();
        }
        exec(impl_->db, "COMMIT");
    } catch (...) {
        sqlite3_exec(impl_->db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

std::vector<StemRecord> LibraryDb::stems(std::int64_t songId) const
{
    Statement s(impl_->db, R"sql(
        SELECT stems.type, stems.file, stems.gain, model_versions.name
        FROM stems JOIN model_versions ON model_versions.id = stems.model_version_id
        WHERE stems.song_id = ? ORDER BY stems.rowid)sql");
    s.bind(1, songId);
    std::vector<StemRecord> result;
    while (s.step()) result.push_back({s.text(0), s.text(1), static_cast<float>(s.real(2)), s.text(3)});
    return result;
}

}  // namespace sinter::library
