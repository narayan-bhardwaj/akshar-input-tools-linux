#include "fetcher.h"
#include "languages.h"
#include <curl/curl.h>
#include <algorithm>
#include <cctype>
#include <iostream>
#include <sstream>

namespace akshar {

static size_t WriteCallback(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t total = size * nmemb;
    std::string *mem = static_cast<std::string *>(userp);
    mem->append(static_cast<char *>(contents), total);
    return total;
}

HttpFetcher::HttpFetcher() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

HttpFetcher::~HttpFetcher() {
    curl_global_cleanup();
}

std::vector<std::string> HttpFetcher::parseGoogleResponse(const std::string &rawJson, const std::string &word, int num) {
    std::vector<std::string> candidates;

    if (rawJson.find("\"SUCCESS\"") == std::string::npos) {
        return {};
    }

    size_t wordPos = rawJson.find("\"" + word + "\"");
    if (wordPos == std::string::npos) {
        wordPos = rawJson.find("\"SUCCESS\"");
    }

    size_t bracketOpen = rawJson.find("[", wordPos + 1);
    if (bracketOpen == std::string::npos) {
        return {};
    }

    size_t bracketClose = rawJson.find("]", bracketOpen);
    if (bracketClose == std::string::npos) {
        return {};
    }

    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });

    std::string inner = rawJson.substr(bracketOpen + 1, bracketClose - bracketOpen - 1);
    size_t pos = 0;
    while ((pos = inner.find("\"", pos)) != std::string::npos) {
        size_t end = inner.find("\"", pos + 1);
        if (end == std::string::npos) break;

        std::string cand = inner.substr(pos + 1, end - pos - 1);
        // Reject raw English / disallowed ASCII words so they never appear in suggestions or cache
        if (!cand.empty() && !isDisallowedAsciiCandidate(cand) && (wordAllDigits || !isAllAscii(cand))) {
            if (std::find(candidates.begin(), candidates.end(), cand) == candidates.end()) {
                candidates.push_back(cand);
                if (static_cast<int>(candidates.size()) >= num) break;
            }
        }
        pos = end + 1;
    }

    return candidates;
}

std::vector<std::string> HttpFetcher::fetch(const std::string &lang, const std::string &word, int num) {
    if (word.empty()) return {};

    CURL *curl = curl_easy_init();
    if (!curl) return {};

    char *escWord = curl_easy_escape(curl, word.c_str(), word.length());
    char *escLang = curl_easy_escape(curl, lang.c_str(), lang.length());

    std::ostringstream url;
    url << "https://inputtools.google.com/request?text=" << (escWord ? escWord : word)
        << "&itc=" << (escLang ? escLang : lang)
        << "&num=" << num
        << "&cp=0&cs=1&ie=utf-8&oe=utf-8&app=demopage";

    if (escWord) curl_free(escWord);
    if (escLang) curl_free(escLang);

    std::string readBuffer;
    curl_easy_setopt(curl, CURLOPT_URL, url.str().c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &readBuffer);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Akshar-Core/1.0");

    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        return {};
    }

    return parseGoogleResponse(readBuffer, word, num);
}

} // namespace akshar
