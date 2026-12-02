#include "library/library_db.h"

#include <sqlite3.h>

#include <cstring>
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
    // 2: beats, one row per song: every beat time and the Beat 1 indices in one blob
    //    (little-endian: u32 beat count, u32 Beat 1 count, f64 times[], u32 indices[])
    R"sql(
    CREATE TABLE beats (
        song_id          INTEGER PRIMARY KEY REFERENCES songs (id) ON DELETE CASCADE,
        data             BLOB    NOT NULL,
        model_version_id INTEGER NOT NULL REFERENCES model_versions (id)
    );
    )sql",
    // 3: key and tuning, one row per song (key per section comes with sections)
    R"sql(
    CREATE TABLE keys (
        song_id          INTEGER PRIMARY KEY REFERENCES songs (id) ON DELETE CASCADE,
        key              INTEGER NOT NULL,
        confidence       REAL    NOT NULL,
        probabilities    BLOB    NOT NULL,
        tuning_cents     REAL    NOT NULL,
        model_version_id INTEGER NOT NULL REFERENCES model_versions (id)
    );
    )sql",
    // 4: manual fixes, one row per song with any (role reassignments come with flexible slots)
    R"sql(
    CREATE TABLE user_overrides (
        song_id        INTEGER PRIMARY KEY REFERENCES songs (id) ON DELETE CASCADE,
        beat_one_shift INTEGER NOT NULL,
        tempo_scale    INTEGER NOT NULL,
        key            INTEGER
    );
    )sql",
    // 5: each stem's integrated loudness (LUFS; NULL until measured, -200 when silent)
    R"sql(
    ALTER TABLE stems ADD COLUMN loudness REAL;
    )sql",
    // 6: sections: one row per song saying which model found them (also when it found none),
    //    and one row per section, in seconds, with its key once found (NULL until then)
    R"sql(
    CREATE TABLE section_sets (
        song_id          INTEGER PRIMARY KEY REFERENCES songs (id) ON DELETE CASCADE,
        model_version_id INTEGER NOT NULL REFERENCES model_versions (id)
    );
    CREATE TABLE sections (
        song_id        INTEGER NOT NULL REFERENCES songs (id) ON DELETE CASCADE,
        idx            INTEGER NOT NULL,
        start          REAL    NOT NULL,
        end_time       REAL    NOT NULL,
        label          TEXT    NOT NULL,
        key            INTEGER,
        key_confidence REAL,
        PRIMARY KEY (song_id, idx)
    );
    )sql",
    // 7: hand-edited sections (part of the manual fixes): the whole list, start in seconds
    R"sql(
    CREATE TABLE user_sections (
        song_id INTEGER NOT NULL REFERENCES songs (id) ON DELETE CASCADE,
        idx     INTEGER NOT NULL,
        start   REAL    NOT NULL,
        label   TEXT    NOT NULL,
        PRIMARY KEY (song_id, idx)
    );
    )sql",
    // 8: stem features: energy in 8 bands every 0.5 s, one blob per stem
    //    (little-endian: u32 frame count, f32 hop seconds, f32 power[frames * 8]); go with the stem
    R"sql(
    CREATE TABLE stem_features (
        song_id          INTEGER NOT NULL,
        type             TEXT    NOT NULL,
        data             BLOB    NOT NULL,
        model_version_id INTEGER NOT NULL REFERENCES model_versions (id),
        PRIMARY KEY (song_id, type),
        FOREIGN KEY (song_id, type) REFERENCES stems (song_id, type) ON DELETE CASCADE
    );
    )sql",
    // 9: each stem's suggested role (library/role.h: groove, low_end, lead, texture), with the
    //    version of the rule that suggested it; goes with the stem
    R"sql(
    CREATE TABLE stem_roles (
        song_id          INTEGER NOT NULL,
        type             TEXT    NOT NULL,
        role             TEXT    NOT NULL,
        model_version_id INTEGER NOT NULL REFERENCES model_versions (id),
        PRIMARY KEY (song_id, type),
        FOREIGN KEY (song_id, type) REFERENCES stems (song_id, type) ON DELETE CASCADE
    );
    )sql",
    // 10: role reassignments (part of the manual fixes): by stem type, so they outlive a new split
    R"sql(
    CREATE TABLE user_roles (
        song_id INTEGER NOT NULL REFERENCES songs (id) ON DELETE CASCADE,
        type    TEXT    NOT NULL,
        role    TEXT    NOT NULL,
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
    Statement& bind(int i, const std::vector<std::uint8_t>& v)
    {
        check(sqlite3_bind_blob(stmt_, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT));
        return *this;
    }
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

    Statement& bindNull(int i) { check(sqlite3_bind_null(stmt_, i)); return *this; }
    bool isNull(int col) const { return sqlite3_column_type(stmt_, col) == SQLITE_NULL; }
    std::int64_t integer(int col) const { return sqlite3_column_int64(stmt_, col); }
    double real(int col) const { return sqlite3_column_double(stmt_, col); }
    std::string text(int col) const
    {
        const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, col));
        return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(stmt_, col))) : std::string();
    }

    std::vector<std::uint8_t> blob(int col) const
    {
        const auto* p = static_cast<const std::uint8_t*>(sqlite3_column_blob(stmt_, col));
        return p ? std::vector<std::uint8_t>(p, p + sqlite3_column_bytes(stmt_, col)) : std::vector<std::uint8_t>();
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

std::int64_t modelVersionId(sqlite3* db, const std::string& name)
{
    Statement s(db, "INSERT INTO model_versions (name) VALUES (?) ON CONFLICT (name) DO UPDATE SET name = name RETURNING id");
    s.bind(1, name);
    if (!s.step()) throw std::runtime_error("library database: no model version id");
    const std::int64_t id = s.integer(0);
    while (s.step()) {}
    return id;
}

// Beat blob (see migration 2). Windows on x64 is little-endian, so the bytes are copied as they are.
std::vector<std::uint8_t> packBeats(const BeatRecord& r)
{
    const std::uint32_t counts[2] = {static_cast<std::uint32_t>(r.beats.size()),
                                     static_cast<std::uint32_t>(r.downbeats.size())};
    std::vector<std::uint8_t> out(sizeof counts + r.beats.size() * sizeof(double) +
                                  r.downbeats.size() * sizeof(std::int32_t));
    std::uint8_t* p = out.data();
    std::memcpy(p, counts, sizeof counts);
    p += sizeof counts;
    std::memcpy(p, r.beats.data(), r.beats.size() * sizeof(double));
    p += r.beats.size() * sizeof(double);
    std::memcpy(p, r.downbeats.data(), r.downbeats.size() * sizeof(std::int32_t));
    return out;
}

BeatRecord unpackBeats(const std::vector<std::uint8_t>& data)
{
    std::uint32_t counts[2] = {};
    if (data.size() < sizeof counts) throw std::runtime_error("library database: damaged beats");
    std::memcpy(counts, data.data(), sizeof counts);
    if (data.size() != sizeof counts + counts[0] * sizeof(double) + counts[1] * sizeof(std::int32_t))
        throw std::runtime_error("library database: damaged beats");
    BeatRecord r;
    r.beats.resize(counts[0]);
    r.downbeats.resize(counts[1]);
    const std::uint8_t* p = data.data() + sizeof counts;
    std::memcpy(r.beats.data(), p, r.beats.size() * sizeof(double));
    std::memcpy(r.downbeats.data(), p + r.beats.size() * sizeof(double), r.downbeats.size() * sizeof(std::int32_t));
    return r;
}

// Feature blob (see migration 8).
std::vector<std::uint8_t> packFeatures(const analysis::FeatureFrames& f)
{
    const auto frames = static_cast<std::uint32_t>(f.frames());
    std::vector<std::uint8_t> out(sizeof frames + sizeof f.hopSeconds + f.power.size() * sizeof(float));
    std::memcpy(out.data(), &frames, sizeof frames);
    std::memcpy(out.data() + sizeof frames, &f.hopSeconds, sizeof f.hopSeconds);
    std::memcpy(out.data() + sizeof frames + sizeof f.hopSeconds, f.power.data(), f.power.size() * sizeof(float));
    return out;
}

analysis::FeatureFrames unpackFeatures(const std::vector<std::uint8_t>& data)
{
    std::uint32_t frames = 0;
    analysis::FeatureFrames f;
    const size_t header = sizeof frames + sizeof f.hopSeconds;
    if (data.size() < header) throw std::runtime_error("library database: damaged features");
    std::memcpy(&frames, data.data(), sizeof frames);
    std::memcpy(&f.hopSeconds, data.data() + sizeof frames, sizeof f.hopSeconds);
    const size_t values = static_cast<size_t>(frames) * analysis::kFeatureBands;
    if (data.size() != header + values * sizeof(float)) throw std::runtime_error("library database: damaged features");
    f.power.resize(values);
    std::memcpy(f.power.data(), data.data() + header, values * sizeof(float));
    return f;
}

// Inserts or replaces one stem's features (inside the caller's transaction).
void saveFeatures(sqlite3* db, std::int64_t songId, const std::string& type, const analysis::FeatureFrames& features)
{
    if (features.power.size() % analysis::kFeatureBands != 0)
        throw std::invalid_argument("library database: features are not whole frames");
    const std::int64_t versionId = modelVersionId(db, features.version);
    Statement s(db, R"sql(
        INSERT INTO stem_features (song_id, type, data, model_version_id) VALUES (?, ?, ?, ?)
        ON CONFLICT (song_id, type) DO UPDATE SET data = excluded.data, model_version_id = excluded.model_version_id)sql");
    s.bind(1, songId).bind(2, type).bind(3, packFeatures(features)).bind(4, versionId);
    s.step();
}

// Inserts or replaces one stem's suggested role (inside the caller's transaction).
void saveRole(sqlite3* db, std::int64_t songId, const std::string& type, const RoleSuggestion& role)
{
    const std::int64_t versionId = modelVersionId(db, role.version);
    Statement s(db, R"sql(
        INSERT INTO stem_roles (song_id, type, role, model_version_id) VALUES (?, ?, ?, ?)
        ON CONFLICT (song_id, type) DO UPDATE SET role = excluded.role, model_version_id = excluded.model_version_id)sql");
    s.bind(1, songId).bind(2, type).bind(3, std::string(roleKey(role.role))).bind(4, versionId);
    s.step();
}

// A role stored as text; an unknown name (from a newer Sinter) reads as nullopt.
std::optional<Role> readRole(const Statement& s, int col)
{
    return roleFromKey(s.text(col));
}

const char* const kSongColumns = "id, hash, path, file_size, file_time, title, duration, added_at";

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
    r.addedAt = s.integer(7);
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
            const std::int64_t versionId = modelVersionId(impl_->db, stem.modelVersion);

            Statement insert(impl_->db, R"sql(
                INSERT INTO stems (song_id, type, file, gain, model_version_id, loudness) VALUES (?, ?, ?, ?, ?, ?))sql");
            insert.bind(1, songId).bind(2, stem.type).bind(3, stem.file);
            insert.bind(4, static_cast<double>(stem.gain)).bind(5, versionId);
            if (stem.loudness) insert.bind(6, *stem.loudness);
            else insert.bindNull(6);
            insert.step();
            if (stem.features) saveFeatures(impl_->db, songId, stem.type, *stem.features);
            if (stem.suggestedRole) saveRole(impl_->db, songId, stem.type, *stem.suggestedRole);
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
        SELECT stems.type, stems.file, stems.gain, model_versions.name, stems.loudness, stem_features.data, fv.name,
               stem_roles.role, rv.name
        FROM stems JOIN model_versions ON model_versions.id = stems.model_version_id
        LEFT JOIN stem_features ON stem_features.song_id = stems.song_id AND stem_features.type = stems.type
        LEFT JOIN model_versions AS fv ON fv.id = stem_features.model_version_id
        LEFT JOIN stem_roles ON stem_roles.song_id = stems.song_id AND stem_roles.type = stems.type
        LEFT JOIN model_versions AS rv ON rv.id = stem_roles.model_version_id
        WHERE stems.song_id = ? ORDER BY stems.rowid)sql");
    s.bind(1, songId);
    std::vector<StemRecord> result;
    while (s.step()) {
        result.push_back({s.text(0), s.text(1), static_cast<float>(s.real(2)), s.text(3)});
        if (!s.isNull(4)) result.back().loudness = s.real(4);
        if (!s.isNull(5)) {
            result.back().features = unpackFeatures(s.blob(5));
            result.back().features->version = s.text(6);
        }
        if (!s.isNull(7))
            if (const auto role = readRole(s, 7)) result.back().suggestedRole = RoleSuggestion{*role, s.text(8)};
    }
    return result;
}

void LibraryDb::setStemLoudness(std::int64_t songId, const std::string& type, double loudness)
{
    Statement s(impl_->db, "UPDATE stems SET loudness = ? WHERE song_id = ? AND type = ?");
    s.bind(1, loudness).bind(2, songId).bind(3, type);
    s.step();
}

void LibraryDb::setStemFeatures(std::int64_t songId, const std::string& type, const analysis::FeatureFrames& features)
{
    exec(impl_->db, "BEGIN");
    try {
        saveFeatures(impl_->db, songId, type, features);
        exec(impl_->db, "COMMIT");
    } catch (...) {
        sqlite3_exec(impl_->db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

void LibraryDb::setStemRole(std::int64_t songId, const std::string& type, const RoleSuggestion& role)
{
    exec(impl_->db, "BEGIN");
    try {
        saveRole(impl_->db, songId, type, role);
        exec(impl_->db, "COMMIT");
    } catch (...) {
        sqlite3_exec(impl_->db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

void LibraryDb::setBeats(std::int64_t songId, const BeatRecord& beats)
{
    for (const std::int32_t i : beats.downbeats)
        if (i < 0 || static_cast<size_t>(i) >= beats.beats.size())
            throw std::invalid_argument("library database: Beat 1 index out of range");
    exec(impl_->db, "BEGIN");
    try {
        const std::int64_t versionId = modelVersionId(impl_->db, beats.modelVersion);
        Statement s(impl_->db, R"sql(
            INSERT INTO beats (song_id, data, model_version_id) VALUES (?, ?, ?)
            ON CONFLICT (song_id) DO UPDATE SET data = excluded.data, model_version_id = excluded.model_version_id)sql");
        s.bind(1, songId).bind(2, packBeats(beats)).bind(3, versionId);
        s.step();
        exec(impl_->db, "COMMIT");
    } catch (...) {
        sqlite3_exec(impl_->db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

std::optional<BeatRecord> LibraryDb::beats(std::int64_t songId) const
{
    Statement s(impl_->db, R"sql(
        SELECT beats.data, model_versions.name
        FROM beats JOIN model_versions ON model_versions.id = beats.model_version_id
        WHERE beats.song_id = ?)sql");
    s.bind(1, songId);
    if (!s.step()) return std::nullopt;
    BeatRecord r = unpackBeats(s.blob(0));
    r.modelVersion = s.text(1);
    return r;
}

void LibraryDb::setKey(std::int64_t songId, const KeyRecord& key)
{
    if (key.key < 0 || key.key >= 24) throw std::invalid_argument("library database: key out of range");
    exec(impl_->db, "BEGIN");
    try {
        const std::int64_t versionId = modelVersionId(impl_->db, key.modelVersion);
        std::vector<std::uint8_t> probabilities(sizeof key.probabilities);
        std::memcpy(probabilities.data(), key.probabilities.data(), sizeof key.probabilities);
        Statement s(impl_->db, R"sql(
            INSERT INTO keys (song_id, key, confidence, probabilities, tuning_cents, model_version_id)
            VALUES (?, ?, ?, ?, ?, ?)
            ON CONFLICT (song_id) DO UPDATE SET key = excluded.key, confidence = excluded.confidence,
                probabilities = excluded.probabilities, tuning_cents = excluded.tuning_cents,
                model_version_id = excluded.model_version_id)sql");
        s.bind(1, songId).bind(2, static_cast<std::int64_t>(key.key)).bind(3, static_cast<double>(key.confidence));
        s.bind(4, probabilities).bind(5, key.tuningCents).bind(6, versionId);
        s.step();
        exec(impl_->db, "COMMIT");
    } catch (...) {
        sqlite3_exec(impl_->db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

void LibraryDb::setSections(std::int64_t songId, const SectionsRecord& record)
{
    exec(impl_->db, "BEGIN");
    try {
        const std::int64_t versionId = modelVersionId(impl_->db, record.modelVersion);
        Statement set(impl_->db, R"sql(
            INSERT INTO section_sets (song_id, model_version_id) VALUES (?, ?)
            ON CONFLICT (song_id) DO UPDATE SET model_version_id = excluded.model_version_id)sql");
        set.bind(1, songId).bind(2, versionId);
        set.step();
        Statement clear(impl_->db, "DELETE FROM sections WHERE song_id = ?");
        clear.bind(1, songId);
        clear.step();
        for (size_t i = 0; i < record.sections.size(); ++i) {
            const SectionRecord& r = record.sections[i];
            if (r.key && (*r.key < 0 || *r.key >= 24)) throw std::invalid_argument("library database: key out of range");
            Statement s(impl_->db, R"sql(
                INSERT INTO sections (song_id, idx, start, end_time, label, key, key_confidence)
                VALUES (?, ?, ?, ?, ?, ?, ?))sql");
            s.bind(1, songId).bind(2, static_cast<std::int64_t>(i)).bind(3, r.start).bind(4, r.end).bind(5, r.label);
            if (r.key) s.bind(6, static_cast<std::int64_t>(*r.key)).bind(7, static_cast<double>(r.keyConfidence));
            else s.bindNull(6).bindNull(7);
            s.step();
        }
        exec(impl_->db, "COMMIT");
    } catch (...) {
        sqlite3_exec(impl_->db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

std::optional<SectionsRecord> LibraryDb::sections(std::int64_t songId) const
{
    Statement set(impl_->db, R"sql(
        SELECT model_versions.name FROM section_sets
        JOIN model_versions ON model_versions.id = section_sets.model_version_id
        WHERE section_sets.song_id = ?)sql");
    set.bind(1, songId);
    if (!set.step()) return std::nullopt;
    SectionsRecord record;
    record.modelVersion = set.text(0);
    Statement s(impl_->db, R"sql(
        SELECT start, end_time, label, key, key_confidence, key IS NULL FROM sections
        WHERE song_id = ? ORDER BY idx)sql");
    s.bind(1, songId);
    while (s.step()) {
        SectionRecord r;
        r.start = s.real(0);
        r.end = s.real(1);
        r.label = s.text(2);
        if (s.integer(5) == 0) {
            r.key = static_cast<std::int32_t>(s.integer(3));
            r.keyConfidence = static_cast<float>(s.real(4));
        }
        record.sections.push_back(std::move(r));
    }
    return record;
}

std::optional<KeyRecord> LibraryDb::key(std::int64_t songId) const
{
    Statement s(impl_->db, R"sql(
        SELECT keys.key, keys.confidence, keys.probabilities, keys.tuning_cents, model_versions.name
        FROM keys JOIN model_versions ON model_versions.id = keys.model_version_id
        WHERE keys.song_id = ?)sql");
    s.bind(1, songId);
    if (!s.step()) return std::nullopt;
    KeyRecord r;
    r.key = static_cast<std::int32_t>(s.integer(0));
    r.confidence = static_cast<float>(s.real(1));
    const auto probabilities = s.blob(2);
    if (probabilities.size() != sizeof r.probabilities) throw std::runtime_error("library database: damaged key");
    std::memcpy(r.probabilities.data(), probabilities.data(), sizeof r.probabilities);
    r.tuningCents = s.real(3);
    r.modelVersion = s.text(4);
    return r;
}

void LibraryDb::removeSong(std::int64_t songId)
{
    Statement s(impl_->db, "DELETE FROM songs WHERE id = ?");  // every other table cascades
    s.bind(1, songId);
    s.step();
}

void LibraryDb::setOverrides(std::int64_t songId, const Overrides& overrides)
{
    if (overrides.key && (*overrides.key < 0 || *overrides.key >= 24))
        throw std::invalid_argument("library database: key out of range");
    exec(impl_->db, "BEGIN");
    try {
        for (const char* sql : {"DELETE FROM user_overrides WHERE song_id = ?", "DELETE FROM user_sections WHERE song_id = ?",
                                "DELETE FROM user_roles WHERE song_id = ?"}) {
            Statement s(impl_->db, sql);
            s.bind(1, songId);
            s.step();
        }
        if (!overrides.empty()) {
            Statement s(impl_->db, R"sql(
                INSERT INTO user_overrides (song_id, beat_one_shift, tempo_scale, key) VALUES (?, ?, ?, ?))sql");
            s.bind(1, songId).bind(2, static_cast<std::int64_t>(overrides.beatOneShift));
            s.bind(3, static_cast<std::int64_t>(overrides.tempoScale));
            if (overrides.key) s.bind(4, static_cast<std::int64_t>(*overrides.key));
            else s.bindNull(4);
            s.step();
        }
        for (size_t i = 0; i < overrides.sections.size(); ++i) {
            Statement s(impl_->db, "INSERT INTO user_sections (song_id, idx, start, label) VALUES (?, ?, ?, ?)");
            s.bind(1, songId).bind(2, static_cast<std::int64_t>(i)).bind(3, overrides.sections[i].start);
            s.bind(4, overrides.sections[i].label);
            s.step();
        }
        for (const auto& fix : overrides.roles) {
            Statement s(impl_->db, "INSERT INTO user_roles (song_id, type, role) VALUES (?, ?, ?)");
            s.bind(1, songId).bind(2, fix.type).bind(3, std::string(roleKey(fix.role)));
            s.step();
        }
        exec(impl_->db, "COMMIT");
    } catch (...) {
        sqlite3_exec(impl_->db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

Overrides LibraryDb::overrides(std::int64_t songId) const
{
    Statement s(impl_->db, "SELECT beat_one_shift, tempo_scale, key FROM user_overrides WHERE song_id = ?");
    s.bind(1, songId);
    Overrides r;
    if (!s.step()) return r;  // setOverrides() always writes this row when there is any fix
    r.beatOneShift = static_cast<std::int32_t>(s.integer(0));
    r.tempoScale = static_cast<std::int32_t>(s.integer(1));
    if (!s.isNull(2)) r.key = static_cast<std::int32_t>(s.integer(2));
    Statement sections(impl_->db, "SELECT start, label FROM user_sections WHERE song_id = ? ORDER BY idx");
    sections.bind(1, songId);
    while (sections.step()) r.sections.push_back({sections.real(0), sections.text(1)});
    Statement roles(impl_->db, "SELECT type, role FROM user_roles WHERE song_id = ?");
    roles.bind(1, songId);
    while (roles.step())
        if (const auto role = readRole(roles, 1)) r.setRole(roles.text(0), role);
    return r;
}

}  // namespace sinter::library
