/**
 * Pillar 4: Thread-safe Google Input Tools HTTP client backed by libcurl.
 * Reuses thread-local CURL handles, enforces a 1 MiB response cap, and supports
 * cooperative cancellation via the shared worker-pool atomic flag on shutdown.
 */
#include "pillars/fetcher.h"
#include "util/json_util.h"
#include "languages.h"
#include <curl/curl.h>
#include <algorithm>
#include <cctype>
#include <climits>
#include <mutex>
#include <sstream>

namespace akshar {

namespace {

constexpr size_t MAX_RESPONSE_BYTES = 1024 * 1024; // 1 MiB safety cap

std::once_flag gCurlInitOnce;
std::atomic<bool> gCurlInitOk{false};

bool ensureCurlGlobalInit() {
    std::call_once(gCurlInitOnce, []() {
        gCurlInitOk.store(curl_global_init(CURL_GLOBAL_DEFAULT) == 0, std::memory_order_release);
    });
    return gCurlInitOk.load(std::memory_order_acquire);
}

struct ThreadLocalCurl {
    CURL *handle = nullptr;
    ~ThreadLocalCurl() {
        if (handle) {
            curl_easy_cleanup(handle);
            handle = nullptr;
        }
    }
    CURL *get() {
        if (!handle) {
            handle = curl_easy_init();
        } else {
            curl_easy_reset(handle);
        }
        return handle;
    }
};

struct WriteState {
    std::string buffer;
    bool overflow = false;
};

size_t WriteCallback(void *contents, size_t size, size_t nmemb, void *userp) {
    if (nmemb != 0 && size > MAX_RESPONSE_BYTES / nmemb) {
        static_cast<WriteState *>(userp)->overflow = true;
        return 0;
    }
    size_t total = size * nmemb;
    auto *state = static_cast<WriteState *>(userp);
    if (state->buffer.size() + total > MAX_RESPONSE_BYTES) {
        state->overflow = true;
        return 0;
    }
    state->buffer.append(static_cast<char *>(contents), total);
    return total;
}

int ProgressCallback(void *clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const auto *cancelFlag = static_cast<const std::atomic<bool> *>(clientp);
    return (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) ? 1 : 0;
}

} // namespace

HttpFetcher::HttpFetcher() {
    ensureCurlGlobalInit();
}

HttpFetcher::~HttpFetcher() = default;

std::vector<std::string> HttpFetcher::parseGoogleResponse(const std::string &rawJson,
                                                          const std::string &word,
                                                          int num) {
    if (num <= 0) return {};

    std::vector<std::string> parsed;
    if (!json::parseGoogleInputToolsResponse(rawJson, parsed)) {
        return {};
    }

    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });

    std::vector<std::string> candidates;
    candidates.reserve(std::min<size_t>(parsed.size(), static_cast<size_t>(num)));
    for (auto &cand : parsed) {
        if (!cand.empty() && !isDisallowedAsciiCandidate(cand) && (wordAllDigits || !isAllAscii(cand))) {
            if (std::find(candidates.begin(), candidates.end(), cand) == candidates.end()) {
                candidates.push_back(std::move(cand));
                if (static_cast<int>(candidates.size()) >= num) break;
            }
        }
    }
    return candidates;
}

std::vector<std::string> HttpFetcher::fetch(const std::string &lang,
                                            const std::string &word,
                                            int num,
                                            const std::atomic<bool> *cancelFlag) {
    if (word.empty() || num <= 0) return {};
    if (word.length() > static_cast<size_t>(INT_MAX) || lang.length() > static_cast<size_t>(INT_MAX)) return {};
    if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) return {};

    if (!ensureCurlGlobalInit()) return {};
    thread_local ThreadLocalCurl tlCurl;
    CURL *curl = tlCurl.get();
    if (!curl) return {};

    char *escWord = curl_easy_escape(curl, word.c_str(), static_cast<int>(word.length()));
    char *escLang = curl_easy_escape(curl, lang.c_str(), static_cast<int>(lang.length()));

    const bool escOk = (escWord != nullptr && escLang != nullptr);
    std::ostringstream url;
    if (escOk) {
        url << "https://inputtools.google.com/request?text=" << escWord
            << "&itc=" << escLang
            << "&num=" << num
            << "&cp=0&cs=1&ie=utf-8&oe=utf-8&app=demopage";
    }

    if (escWord) curl_free(escWord);
    if (escLang) curl_free(escLang);
    if (!escOk) return {};

    WriteState writeState;
    curl_easy_setopt(curl, CURLOPT_URL, url.str().c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &writeState);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 2L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Akshar-Core/1.0");
    if (cancelFlag) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, ProgressCallback);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool> *>(cancelFlag));
    }

    CURLcode res = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);

    if (res != CURLE_OK || writeState.overflow || httpCode < 200 || httpCode >= 300) {
        return {};
    }

    return parseGoogleResponse(writeState.buffer, word, num);
}

} // namespace akshar
