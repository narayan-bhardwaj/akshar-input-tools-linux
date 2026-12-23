/**
 * Public C ABI facade (`libakshar.so`) orchestrating all transliteration pillars,
 * zero-copy AKSHAR5 word/emoji tries, weighted ranking, readiness metrics, and a
 * bounded cancelable background worker pool for async Google Input Tools requests.
 */
#include "../include/akshar.h"
#include "pillars/cache.h"
#include "pillars/fetcher.h"
#include "languages.h"
#include "language_registry.h"
#include "scorer.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr size_t MAX_PENDING_ASYNC_TASKS = 16;
constexpr size_t ASYNC_WORKER_COUNT = 2;

std::string toLowerAscii(const std::string &word) {
    std::string out = word;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string normalizeEmojiQuery(const std::string &word) {
    auto isTrimChar = [](unsigned char c) {
        return std::isspace(c) || c == '.' || c == ',' || c == '!' || c == '?' ||
               c == ';' || c == ':' || c == '"' || c == '\'' || c == '(' ||
               c == ')' || c == '[' || c == ']' || c == '{' || c == '}';
    };
    size_t start = 0;
    while (start < word.size() && isTrimChar(static_cast<unsigned char>(word[start]))) {
        ++start;
    }
    size_t end = word.size();
    while (end > start && isTrimChar(static_cast<unsigned char>(word[end - 1]))) {
        --end;
    }
    std::string out;
    out.reserve(end - start);
    bool lastSpace = false;
    for (size_t i = start; i < end; ++i) {
        unsigned char c = static_cast<unsigned char>(word[i]);
        if (std::isspace(c)) {
            if (!lastSpace) {
                out.push_back(' ');
                lastSpace = true;
            }
        } else {
            out.push_back(static_cast<char>(std::tolower(c)));
            lastSpace = false;
        }
    }
    return out;
}

void filterIndicCandidates(const std::string &word, std::vector<std::string> &list) {
    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });
    list.erase(std::remove_if(list.begin(), list.end(), [&](const std::string &c) {
        return c.empty() || akshar::isDisallowedAsciiCandidate(c) || (!wordAllDigits && akshar::isAllAscii(c));
    }), list.end());
}

void appendUnique(std::vector<std::string> &dst, const std::vector<std::string> &src) {
    for (const auto &item : src) {
        if (std::find(dst.begin(), dst.end(), item) == dst.end()) {
            dst.push_back(item);
        }
    }
}

std::string stripVariationSelectors(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (i + 2 < s.size() &&
            static_cast<unsigned char>(s[i]) == 0xEF &&
            static_cast<unsigned char>(s[i + 1]) == 0xB8 &&
            (static_cast<unsigned char>(s[i + 2]) == 0x8E ||
             static_cast<unsigned char>(s[i + 2]) == 0x8F)) {
            i += 3;
            continue;
        }
        out.push_back(s[i++]);
    }
    return out;
}

bool hasVs16(const std::string &s) {
    return s.find("\xEF\xB8\x8F") != std::string::npos;
}

void appendUniqueEmoji(std::vector<std::string> &dst, const std::vector<std::string> &src) {
    for (const auto &item : src) {
        const std::string base = stripVariationSelectors(item);
        auto it = std::find_if(dst.begin(), dst.end(), [&](const std::string &existing) {
            return stripVariationSelectors(existing) == base;
        });
        if (it == dst.end()) {
            dst.push_back(item);
        } else if (hasVs16(item) && !hasVs16(*it)) {
            *it = item;
        }
    }
}

struct AsyncTask {
    std::function<void()> run;
    AksharCallback cancelCallback = nullptr;
    void *userData = nullptr;
};

class AsyncWorkerPool {
public:
    AsyncWorkerPool() = default;

    ~AsyncWorkerPool() {
        stop();
    }

    const std::atomic<bool> *cancelFlag() const { return &cancelFlag_; }

    void enqueue(AsyncTask task) {
        AsyncTask dropped;
        bool hasDropped = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) {
                dropped = std::move(task);
                hasDropped = true;
            } else {
                if (workers_.empty()) {
                    for (size_t i = 0; i < ASYNC_WORKER_COUNT; ++i) {
                        workers_.emplace_back([this]() { workerLoop(); });
                    }
                }
                if (queue_.size() >= MAX_PENDING_ASYNC_TASKS) {
                    dropped = std::move(queue_.front());
                    queue_.pop_front();
                    hasDropped = true;
                }
                queue_.push_back(std::move(task));
                cv_.notify_one();
            }
        }
        if (hasDropped && dropped.cancelCallback) {
            try {
                dropped.cancelCallback(nullptr, dropped.userData);
            } catch (...) {}
        }
    }

    void stop() {
        std::deque<AsyncTask> remaining;
        std::vector<std::thread> toJoin;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) return;
            stopping_ = true;
            cancelFlag_.store(true, std::memory_order_relaxed);
            remaining.swap(queue_);
            toJoin.swap(workers_);
        }
        cv_.notify_all();
        for (auto &t : toJoin) {
            if (t.joinable()) t.join();
        }
        for (auto &task : remaining) {
            if (task.cancelCallback) {
                try {
                    task.cancelCallback(nullptr, task.userData);
                } catch (...) {}
            }
        }
    }

private:
    void workerLoop() {
        while (true) {
            AsyncTask task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
                if (stopping_ && queue_.empty()) {
                    return;
                }
                task = std::move(queue_.front());
                queue_.pop_front();
            }
            try {
                if (task.run) task.run();
            } catch (...) {}
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<AsyncTask> queue_;
    std::vector<std::thread> workers_;
    bool stopping_ = false;
    std::atomic<bool> cancelFlag_{false};
};

} // namespace

struct AksharEngine {
    std::unique_ptr<akshar::CacheManager> cache;
    std::unique_ptr<akshar::HttpFetcher> fetcher;
    std::unique_ptr<akshar::LanguageRegistry> registry;
    AsyncWorkerPool workerPool;

    explicit AksharEngine(const char *dbPath) {
        cache = std::make_unique<akshar::CacheManager>(dbPath ? dbPath : "");
        fetcher = std::make_unique<akshar::HttpFetcher>();
        registry = std::make_unique<akshar::LanguageRegistry>();
    }

    ~AksharEngine() {
        workerPool.stop();
    }
};

static AksharCandidates *make_candidates_struct(const std::vector<std::string> &list) {
    auto *res = static_cast<AksharCandidates *>(std::malloc(sizeof(AksharCandidates)));
    if (!res) return nullptr;

    res->count = list.size();
    if (res->count == 0) {
        res->items = nullptr;
        return res;
    }

    res->items = static_cast<char **>(std::malloc(sizeof(char *) * res->count));
    if (!res->items) {
        std::free(res);
        return nullptr;
    }

    for (size_t i = 0; i < res->count; ++i) {
        res->items[i] = strdup(list[i].c_str());
        if (!res->items[i]) {
            for (size_t j = 0; j < i; ++j) {
                std::free(res->items[j]);
            }
            std::free(res->items);
            std::free(res);
            return nullptr;
        }
    }
    return res;
}

extern "C" {

AksharEngine *akshar_engine_create(const char *custom_db_path) {
    try {
        return new AksharEngine(custom_db_path);
    } catch (...) {
        return nullptr;
    }
}

void akshar_engine_destroy(AksharEngine *engine) {
    delete engine;
}

// Pillar 1: Pure Algorithmic Rules Only (0 manual word mappings)
AksharCandidates *akshar_transliterate_rules(AksharEngine *engine,
                                            const char *lang_code,
                                            const char *word,
                                            int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    int num = max_candidates > 0 ? max_candidates : 5;
    std::vector<std::string> results;
    auto pack = engine->registry->getOrLoad(cleanLang);
    if (pack && pack->rules) {
        results = pack->rules->transliterate(word, num);
    }
    filterIndicCandidates(word, results);
    if (static_cast<int>(results.size()) > num) {
        results.resize(num);
    }
    return make_candidates_struct(results);
}

// Pillar 2: Trie Dictionary Lookup Only
AksharCandidates *akshar_dictionary_lookup(AksharEngine *engine,
                                          const char *lang_code,
                                          const char *word,
                                          int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    int num = max_candidates > 0 ? max_candidates : 5;

    std::vector<std::string> results;
    auto pack = engine->registry->getOrLoad(cleanLang);
    if (pack && pack->dict && pack->dict->lookup(cleanLang, word, results)) {
        filterIndicCandidates(word, results);
        if (static_cast<int>(results.size()) > num) {
            results.resize(num);
        }
    }
    return make_candidates_struct(results);
}

bool akshar_dictionary_load_file(AksharEngine *engine,
                                 const char *lang_code,
                                 const char *file_path) {
    if (!engine || !lang_code || !file_path) return false;
    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    auto pack = engine->registry->getOrLoad(cleanLang);
    return pack && pack->dict && pack->dict->loadFromFile(file_path, cleanLang);
}

bool akshar_dictionary_load_binary_for_lang(AksharEngine *engine,
                                            const char *lang_code,
                                            const char *bin_path) {
    if (!engine || !lang_code) return false;
    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    auto pack = engine->registry->getOrLoad(cleanLang);
    return pack && pack->dict && pack->dict->loadBinaryForLang(cleanLang, bin_path ? bin_path : "");
}

bool akshar_dictionary_is_loaded_for_lang(AksharEngine *engine,
                                          const char *lang_code) {
    if (!engine || !lang_code) return false;
    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    auto pack = engine->registry->getOrLoad(cleanLang);
    return pack && pack->dict && pack->dict->isBinaryLoaded();
}

bool akshar_dictionary_load_binary(AksharEngine *engine, const char *bin_path) {
    return akshar_dictionary_load_binary_for_lang(engine, "hi", bin_path);
}

bool akshar_dictionary_is_loaded(AksharEngine *engine) {
    return akshar_dictionary_is_loaded_for_lang(engine, "hi");
}

bool akshar_get_pillar_status(AksharEngine *engine,
                              const char *lang_code,
                              AksharLanguageStatus *out_status) {
    if (!engine || !lang_code || !out_status) return false;
    return engine->registry->getPillarStatus(
        lang_code,
        engine->cache && engine->cache->isOpen(),
        engine->fetcher != nullptr,
        *out_status);
}

bool akshar_get_language_metrics(AksharEngine *engine,
                                 const char *lang_code,
                                 AksharLanguageMetrics *out_metrics) {
    if (!engine || !lang_code || !out_metrics) return false;
    const uint32_t cacheCount = (engine->cache && engine->cache->isOpen())
        ? engine->cache->countForLang(lang_code)
        : 0U;
    return engine->registry->getLanguageMetrics(
        lang_code,
        cacheCount,
        engine->fetcher != nullptr,
        *out_metrics);
}

static AksharRankedCandidates *make_ranked_struct(const std::vector<akshar::RankedCandidateItem> &items) {
    auto *res = static_cast<AksharRankedCandidates *>(std::malloc(sizeof(AksharRankedCandidates)));
    if (!res) return nullptr;
    res->count = items.size();
    if (res->count == 0) {
        res->items = nullptr;
        return res;
    }
    res->items = static_cast<AksharRankedCandidate *>(std::calloc(res->count, sizeof(AksharRankedCandidate)));
    if (!res->items) {
        std::free(res);
        return nullptr;
    }
    for (size_t i = 0; i < res->count; ++i) {
        res->items[i].text = strdup(items[i].text.c_str());
        res->items[i].primary_source = strdup(items[i].primarySource.c_str());
        res->items[i].agree_count = items[i].agreeCount;
        if (!res->items[i].text || !res->items[i].primary_source) {
            akshar_free_ranked_candidates(res);
            return nullptr;
        }
    }
    return res;
}

AksharRankedCandidates *akshar_rank_candidates_for_word(AksharEngine *engine,
                                                        const char *lang_code,
                                                        const char *word,
                                                        bool use_cache,
                                                        bool use_dict,
                                                        bool use_rules,
                                                        const char *const *google_items,
                                                        size_t google_count,
                                                        const char *locked_first,
                                                        int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0 || max_candidates <= 0) {
        return make_ranked_struct({});
    }
    const std::string cleanLang = akshar::stripLangSubtag(lang_code);
    const std::string fullLang = akshar::normalizeLangId(cleanLang);
    const std::string wordStr = toLowerAscii(word);
    const int fetchCount = std::max(max_candidates, 10);

    akshar::RankInput rankIn;
    rankIn.maxCandidates = max_candidates;
    if (locked_first && locked_first[0] != '\0') {
        rankIn.lockedFirst = locked_first;
    }

    if (use_cache && cleanLang != "en" && engine->cache) {
        std::vector<std::string> cached;
        std::unordered_map<std::string, uint32_t> hits;
        if (engine->cache->getWithHits(fullLang, wordStr, cached, hits)) {
            rankIn.recent.reserve(cached.size());
            for (size_t i = 0; i < cached.size(); ++i) {
                uint32_t h = 0;
                auto it = hits.find(cached[i]);
                if (it != hits.end()) h = it->second;
                rankIn.recent.push_back({std::move(cached[i]), akshar::normalizeRecentFreq(h, i)});
            }
        }
    }

    auto pack = engine->registry->getOrLoad(cleanLang);
    if (use_dict && pack && pack->dict) {
        std::vector<akshar::DictScoredCandidate> dictRes;
        if (pack->dict->lookupScored(cleanLang, wordStr, dictRes)) {
            double maxNorm = 0.0;
            for (const auto &d : dictRes) {
                if (d.normFreq > maxNorm) maxNorm = d.normFreq;
            }
            rankIn.dict.reserve(dictRes.size());
            for (size_t i = 0; i < dictRes.size(); ++i) {
                const double relNorm = maxNorm > 1e-9
                    ? std::clamp(dictRes[i].normFreq / maxNorm, 0.0, 1.0)
                    : akshar::rankPriorFreq(i);
                rankIn.dict.push_back({std::move(dictRes[i].text), relNorm});
            }
        }
    }

    if (use_rules && pack && pack->rules) {
        std::vector<std::string> ruleRes = pack->rules->transliterate(wordStr, fetchCount);
        rankIn.rules.reserve(ruleRes.size());
        for (size_t i = 0; i < ruleRes.size(); ++i) {
            rankIn.rules.push_back({std::move(ruleRes[i]), akshar::rankPriorFreq(i)});
        }
    }

    if (pack && pack->ai) {
        std::vector<std::string> aiRes = pack->ai->infer(wordStr, fetchCount, engine->workerPool.cancelFlag());
        rankIn.ai.reserve(aiRes.size());
        for (size_t i = 0; i < aiRes.size(); ++i) {
            rankIn.ai.push_back({std::move(aiRes[i]), akshar::rankPriorFreq(i)});
        }
    }

    if (google_items && google_count > 0) {
        rankIn.google.reserve(google_count);
        for (size_t i = 0; i < google_count; ++i) {
            if (google_items[i] && google_items[i][0] != '\0') {
                rankIn.google.push_back({google_items[i], akshar::rankPriorFreq(i)});
            }
        }
    }

    auto ranked = akshar::rankMultiPillarCandidates(wordStr, rankIn);
    return make_ranked_struct(ranked);
}

void akshar_free_ranked_candidates(AksharRankedCandidates *candidates) {
    if (!candidates) return;
    if (candidates->items) {
        for (size_t i = 0; i < candidates->count; ++i) {
            std::free(candidates->items[i].text);
            std::free(candidates->items[i].primary_source);
        }
        std::free(candidates->items);
    }
    std::free(candidates);
}

// Unified Offline Transliteration: Pillar 2 (Dictionary Trie) + Pillar 1 (Pure Rules)
AksharCandidates *akshar_transliterate_barahkhadi(AksharEngine *engine,
                                                 const char *lang_code,
                                                 const char *word,
                                                 int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    int num = max_candidates > 0 ? max_candidates : 5;
    std::vector<std::string> combined;
    auto pack = engine->registry->getOrLoad(cleanLang);

    // 1. Query Pillar 2: Trie Dictionary
    if (pack && pack->dict) {
        std::vector<std::string> dictResults;
        if (pack->dict->lookup(cleanLang, word, dictResults)) {
            appendUnique(combined, dictResults);
        }
    }

    // 2. Query Pillar 1: Algorithmic Rule Provider
    if (pack && pack->rules) {
        std::vector<std::string> ruleResults = pack->rules->transliterate(word, num);
        appendUnique(combined, ruleResults);
    }

    filterIndicCandidates(word, combined);
    if (static_cast<int>(combined.size()) > num) {
        combined.resize(num);
    }
    return make_candidates_struct(combined);
}

AksharCandidates *akshar_get_emoji_suggestions(AksharEngine *engine,
                                               const char *lang_code,
                                               const char *word,
                                               int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0 || max_candidates <= 0) {
        return make_candidates_struct({});
    }
    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    std::string query = normalizeEmojiQuery(word);
    if (query.empty()) {
        return make_candidates_struct({});
    }
    std::vector<std::string> combined;

    auto pack = engine->registry->getOrLoad(cleanLang);
    if (pack && pack->emojiDict && pack->emojiDict->isBinaryLoaded()) {
        std::vector<std::string> res;
        if (pack->emojiDict->lookup(cleanLang, query, res)) {
            appendUniqueEmoji(combined, res);
        }
    }
    if (static_cast<int>(combined.size()) < max_candidates && cleanLang != "en") {
        auto enPack = engine->registry->getOrLoad("en");
        if (enPack && enPack->emojiDict && enPack->emojiDict->isBinaryLoaded()) {
            std::vector<std::string> res;
            if (enPack->emojiDict->lookup("en", query, res)) {
                appendUniqueEmoji(combined, res);
            }
        }
    }
    if (static_cast<int>(combined.size()) > max_candidates) {
        combined.resize(max_candidates);
    }
    return make_candidates_struct(combined);
}

// Pillar 3: SQLite Cache Query
AksharCandidates *akshar_get_cached_candidates(AksharEngine *engine,
                                               const char *lang_code,
                                               const char *word,
                                               int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    if (cleanLang == "en" || !engine->cache) {
        return make_candidates_struct({});
    }
    std::string fullLang = akshar::normalizeLangId(cleanLang);
    std::string wordStr = toLowerAscii(word);
    int num = max_candidates > 0 ? max_candidates : 5;

    std::vector<std::string> results;
    if (engine->cache->get(fullLang, wordStr, results)) {
        filterIndicCandidates(wordStr, results);
        if (static_cast<int>(results.size()) > num) {
            results.resize(num);
        }
        return make_candidates_struct(results);
    }
    return make_candidates_struct({});
}

// Pillar 4: Google Cloud API
AksharCandidates *akshar_fetch_google_api(AksharEngine *engine,
                                         const char *lang_code,
                                         const char *word,
                                         int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    if (cleanLang == "en" || !akshar::supportsGoogleInputTools(cleanLang)) {
        return make_candidates_struct({});
    }
    std::string fullLang = akshar::normalizeLangId(cleanLang);
    std::string wordStr = toLowerAscii(word);
    int num = max_candidates > 0 ? max_candidates : 5;

    // 1. Check local cache (only short-circuit when cache satisfies requested count)
    std::vector<std::string> results;
    if (engine->cache && engine->cache->get(fullLang, wordStr, results)) {
        filterIndicCandidates(wordStr, results);
        if (static_cast<int>(results.size()) >= num) {
            results.resize(num);
            return make_candidates_struct(results);
        }
    }

    // 2. Fetch from Google endpoint (abortable on engine shutdown)
    std::vector<std::string> netResults = engine->fetcher->fetch(fullLang, wordStr, num, engine->workerPool.cancelFlag());
    filterIndicCandidates(wordStr, netResults);

    // 3. Merge into cache without wiping learned user picks
    if (!netResults.empty()) {
        if (engine->cache) {
            engine->cache->mergeNetwork(fullLang, wordStr, netResults);
        }
        return make_candidates_struct(netResults);
    }
    if (static_cast<int>(results.size()) > num) {
        results.resize(num);
    }
    return make_candidates_struct(results);
}

void akshar_fetch_google_api_async(AksharEngine *engine,
                                   const char *lang_code,
                                   const char *word,
                                   int max_candidates,
                                   AksharCallback callback,
                                   void *user_data) {
    if (!callback) return;
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        callback(nullptr, user_data);
        return;
    }

    std::string langStr = lang_code;
    std::string wordStr = word;

    try {
        engine->workerPool.enqueue(AsyncTask{
            [engine, langStr, wordStr, max_candidates, callback, user_data]() {
                AksharCandidates *res = akshar_fetch_google_api(engine, langStr.c_str(), wordStr.c_str(), max_candidates);
                callback(res, user_data);
            },
            callback,
            user_data,
        });
    } catch (...) {
        callback(nullptr, user_data);
    }
}

AksharCandidates *akshar_transliterate_sync(AksharEngine *engine,
                                           const char *lang_code,
                                           const char *word,
                                           int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    std::string fullLang = akshar::normalizeLangId(cleanLang);
    std::string wordStr = toLowerAscii(word);
    int num = max_candidates > 0 ? max_candidates : 5;
    bool isEnglish = (cleanLang == "en");

    // 1. Try local cache (Pillar 3)
    std::vector<std::string> results;
    if (!isEnglish && engine->cache) {
        std::vector<std::string> cachedResults;
        if (engine->cache->get(fullLang, wordStr, cachedResults)) {
            filterIndicCandidates(wordStr, cachedResults);
            appendUnique(results, cachedResults);
        }
    }

    // 2. Fill remaining slots with Dictionary Trie + Rules + AI (Pillar 2 + Pillar 1 + Pillar 5)
    if (static_cast<int>(results.size()) < num) {
        auto pack = engine->registry->getOrLoad(cleanLang);

        if (pack && pack->dict) {
            std::vector<std::string> dictResults;
            if (pack->dict->lookup(cleanLang, wordStr, dictResults)) {
                appendUnique(results, dictResults);
            }
        }

        if (pack && pack->rules) {
            std::vector<std::string> ruleResults = pack->rules->transliterate(wordStr, num);
            appendUnique(results, ruleResults);
        }

        if (pack && pack->ai && static_cast<int>(results.size()) < num) {
            std::vector<std::string> aiResults = pack->ai->infer(wordStr, num, engine->workerPool.cancelFlag());
            appendUnique(results, aiResults);
        }

        filterIndicCandidates(wordStr, results);
    }

    // 3. Fetch from network (Pillar 4) only for Google-supported languages when local results are short
    if (!isEnglish && akshar::supportsGoogleInputTools(cleanLang) && static_cast<int>(results.size()) < num) {
        std::vector<std::string> netResults = engine->fetcher->fetch(fullLang, wordStr, num, engine->workerPool.cancelFlag());
        filterIndicCandidates(wordStr, netResults);
        if (!netResults.empty()) {
            if (engine->cache) {
                engine->cache->mergeNetwork(fullLang, wordStr, netResults);
            }
            appendUnique(results, netResults);
        }
    }

    if (static_cast<int>(results.size()) > num) {
        results.resize(num);
    }
    return make_candidates_struct(results);
}

void akshar_transliterate_async(AksharEngine *engine,
                               const char *lang_code,
                               const char *word,
                               int max_candidates,
                               AksharCallback callback,
                               void *user_data) {
    if (!callback) return;
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        callback(nullptr, user_data);
        return;
    }

    std::string langStr = lang_code;
    std::string wordStr = word;

    try {
        engine->workerPool.enqueue(AsyncTask{
            [engine, langStr, wordStr, max_candidates, callback, user_data]() {
                AksharCandidates *res = akshar_transliterate_sync(engine, langStr.c_str(), wordStr.c_str(), max_candidates);
                callback(res, user_data);
            },
            callback,
            user_data,
        });
    } catch (...) {
        callback(nullptr, user_data);
    }
}

void akshar_learn_word(AksharEngine *engine,
                      const char *lang_code,
                      const char *word,
                      const char *chosen_candidate) {
    if (!engine || !lang_code || !word || !chosen_candidate) return;
    if (strlen(word) == 0 || strlen(chosen_candidate) == 0) return;
    std::string wordStr = toLowerAscii(word);
    bool wordAllDigits = std::all_of(wordStr.begin(), wordStr.end(),
                                     [](unsigned char c) { return std::isdigit(c); });
    if (akshar::isDisallowedAsciiCandidate(chosen_candidate) ||
        (!wordAllDigits && akshar::isAllAscii(chosen_candidate))) return;
    std::string cleanLang = akshar::stripLangSubtag(lang_code);
    if (cleanLang == "en") return;
    std::string fullLang = akshar::normalizeLangId(cleanLang);
    engine->cache->learn(fullLang, wordStr, chosen_candidate);
}

bool akshar_clear_cache(AksharEngine *engine) {
    if (!engine || !engine->cache) return false;
    return engine->cache->clear();
}

void akshar_free_candidates(AksharCandidates *candidates) {
    if (!candidates) return;
    if (candidates->items) {
        for (size_t i = 0; i < candidates->count; ++i) {
            std::free(candidates->items[i]);
        }
        std::free(candidates->items);
    }
    std::free(candidates);
}

const AksharLanguage *akshar_get_supported_languages(size_t *count) {
    return akshar::getLanguages(count);
}

} // extern "C"
