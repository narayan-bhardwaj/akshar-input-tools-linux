#ifndef CORE_BARAHKHADI_H
#define CORE_BARAHKHADI_H

#include <string>
#include <vector>

namespace akshar {

class BarahkhadiEngine {
public:
    BarahkhadiEngine();
    ~BarahkhadiEngine() = default;

    /**
     * Generate instant phonetic / Barahkhadi candidates for an English word.
     * @param lang The ISO language code (e.g. "hi", "mr", "gu", "bn", "ta", "ur", etc.)
     * @param word The ASCII English input word (e.g. "namaste")
     * @param maxCandidates Maximum number of suggestions to return
     * @return Vector of transliterated candidates in native script
     */
    std::vector<std::string> transliterate(const std::string &lang,
                                           const std::string &word,
                                           int maxCandidates = 5);

private:
    std::string transliterateDevanagari(const std::string &word,
                                        int retroflexMode,
                                        bool endAIsAa,
                                        bool endIIsEe,
                                        bool firstAIsAa,
                                        bool schwaInsertion = false,
                                        bool forceFinalHalant = false);

    std::string transliterateUrdu(const std::string &word);
    std::string convertScript(const std::string &devanagariText, const std::string &lang);
};

} // namespace akshar

#endif // CORE_BARAHKHADI_H
