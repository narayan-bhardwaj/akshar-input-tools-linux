#ifndef CORE_FETCHER_H
#define CORE_FETCHER_H

#include <atomic>
#include <string>
#include <vector>

namespace akshar {

class HttpFetcher {
public:
    HttpFetcher();
    ~HttpFetcher();

    std::vector<std::string> fetch(const std::string &lang,
                                   const std::string &word,
                                   int num = 5,
                                   const std::atomic<bool> *cancelFlag = nullptr);

    static std::vector<std::string> parseGoogleResponse(const std::string &rawJson,
                                                        const std::string &word,
                                                        int num);
};

} // namespace akshar

#endif // CORE_FETCHER_H
