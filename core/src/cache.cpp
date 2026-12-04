#include "cache.h"
#include "languages.h"
#include <algorithm>
#include <cctype>
#include <iostream>
#include <sstream>
#include <filesystem>
#include <cstdlib>

namespace akshar {

namespace fs = std::filesystem;

CacheManager::CacheManager(const std::string &customDbPath)
    : db_(nullptr) {
    if (!customDbPath.empty()) {
        dbPath_ = customDbPath;
    } else {
        dbPath_ = getDefaultDbPath();
    }
    initDb();
}

CacheManager::~CacheManager() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

std::string CacheManager::getDefaultDbPath() {
    const char *home = std::getenv("HOME");
    if (!home) return "/tmp/akshar_cache.sqlite3";

    fs::path dir = fs::path(home) / ".cache" / "akshar-input-tools";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / "cache.sqlite3").string();
}

void CacheManager::initDb() {
    std::lock_guard<std::mutex> lock(mutex_);

    try {
        fs::path p(dbPath_);
        if (p.has_parent_path()) {
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
        }
    } catch (...) {}

    int rc = sqlite3_open_v2(dbPath_.c_str(), &db_,
                             SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                             nullptr);
    if (rc != SQLITE_OK) {
        std::cerr << "[AksharCore] Failed to open SQLite database: " << sqlite3_errmsg(db_) << std::endl;
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return;
    }

    const char *schema =
        "CREATE TABLE IF NOT EXISTS cache ("
        "  lang TEXT,"
        "  word TEXT,"
        "  candidates TEXT,"
        "  hit_count INTEGER DEFAULT 1,"
        "  updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,"
        "  PRIMARY KEY (lang, word)"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_cache_lookup ON cache(lang, word);"
        "PRAGMA journal_mode = WAL;"
        "PRAGMA synchronous = NORMAL;";

    char *errMsg = nullptr;
    rc = sqlite3_exec(db_, schema, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        std::cerr << "[AksharCore] SQLite schema error: " << (errMsg ? errMsg : "unknown") << std::endl;
        sqlite3_free(errMsg);
    }
}

bool CacheManager::get(const std::string &lang, const std::string &word, std::vector<std::string> &outCandidates) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    const char *sql = "SELECT candidates FROM cache WHERE lang = ? AND word = ? LIMIT 1;";
    sqlite3_stmt *stmt = nullptr;

    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }

    sqlite3_bind_text(stmt, 1, lang.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, word.c_str(), -1, SQLITE_STATIC);

    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });

    bool found = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char *text = sqlite3_column_text(stmt, 0);
        if (text) {
            std::string jsonStr = reinterpret_cast<const char*>(text);
            // Parse simple JSON string array: ["cand1", "cand2", ...]
            outCandidates.clear();
            size_t pos = 0;
            while ((pos = jsonStr.find("\"", pos)) != std::string::npos) {
                size_t end = jsonStr.find("\"", pos + 1);
                if (end == std::string::npos) break;
                std::string item = jsonStr.substr(pos + 1, end - pos - 1);
                if (!item.empty() && !isDisallowedAsciiCandidate(item) && (wordAllDigits || !isAllAscii(item))) {
                    outCandidates.push_back(item);
                }
                pos = end + 1;
            }
            if (!outCandidates.empty()) {
                found = true;
            }
        }
    }
    sqlite3_finalize(stmt);

    if (found) {
        const char *updateSql = "UPDATE cache SET hit_count = hit_count + 1, updated_at = CURRENT_TIMESTAMP WHERE lang = ? AND word = ?;";
        sqlite3_stmt *uStmt = nullptr;
        if (sqlite3_prepare_v2(db_, updateSql, -1, &uStmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(uStmt, 1, lang.c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(uStmt, 2, word.c_str(), -1, SQLITE_STATIC);
            sqlite3_step(uStmt);
            sqlite3_finalize(uStmt);
        }
    }

    return found;
}

bool CacheManager::set(const std::string &lang, const std::string &word, const std::vector<std::string> &candidates) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_ || candidates.empty()) return false;

    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });

    std::vector<std::string> filtered;
    filtered.reserve(candidates.size());
    for (const auto &c : candidates) {
        if (!c.empty() && !isDisallowedAsciiCandidate(c) && (wordAllDigits || !isAllAscii(c))) {
            if (std::find(filtered.begin(), filtered.end(), c) == filtered.end()) {
                filtered.push_back(c);
            }
        }
    }
    if (filtered.empty()) return false;

    // Serialize candidates to simple JSON
    std::ostringstream ss;
    ss << "[";
    for (size_t i = 0; i < filtered.size(); ++i) {
        ss << "\"" << filtered[i] << "\"";
        if (i + 1 < filtered.size()) ss << ",";
    }
    ss << "]";
    std::string jsonStr = ss.str();

    const char *sql =
        "INSERT INTO cache (lang, word, candidates, hit_count, updated_at) "
        "VALUES (?, ?, ?, 1, CURRENT_TIMESTAMP) "
        "ON CONFLICT(lang, word) DO UPDATE SET "
        "  candidates = excluded.candidates, "
        "  hit_count = hit_count + 1, "
        "  updated_at = CURRENT_TIMESTAMP;";

    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }

    sqlite3_bind_text(stmt, 1, lang.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, word.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, jsonStr.c_str(), -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool CacheManager::learn(const std::string &lang, const std::string &word, const std::string &chosenCandidate) {
    // Never store raw English words or pure ASCII entries in learned recents
    if (chosenCandidate.empty() || isAllAscii(chosenCandidate)) {
        return false;
    }

    std::vector<std::string> existing;
    get(lang, word, existing);

    // Reorder: place chosenCandidate at index 0
    std::vector<std::string> reordered;
    reordered.push_back(chosenCandidate);
    for (const auto &c : existing) {
        if (c != chosenCandidate && !isAllAscii(c)) {
            reordered.push_back(c);
        }
    }
    return set(lang, word, reordered);
}

} // namespace akshar
