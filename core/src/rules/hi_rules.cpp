/**
 * Dedicated Hindi (Devanagari) phonetic syllable transliteration engine (Pillar 1, tier 3).
 * Generates deterministic Devanagari candidates lazily across schwa-deletion, retroflex,
 * nukta, halant, and nasal-preference variants, plus Devanagari digits and Om/Swastik symbols.
 */
#include "rules/hi_rules.h"
#include "languages.h"
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace akshar::rules {

namespace {

const char *HALANT = "्";

bool startsWith(const std::string &str, size_t pos, const std::string &prefix, bool ignoreCase = false) {
    if (pos + prefix.length() > str.length()) return false;
    for (size_t i = 0; i < prefix.length(); ++i) {
        char c1 = str[pos + i];
        char c2 = prefix[i];
        if (ignoreCase) {
            if (std::tolower(static_cast<unsigned char>(c1)) != std::tolower(static_cast<unsigned char>(c2))) {
                return false;
            }
        } else {
            if (c1 != c2) return false;
        }
    }
    return true;
}

} // namespace

static std::string transliterateDevanagari(const std::string &word,
                                           int retroflexMode,
                                           bool endAIsAa,
                                           bool endIIsEe,
                                           bool firstAIsAa,
                                           bool schwaInsertion = false,
                                           bool forceFinalHalant = false,
                                           bool enableFinalAnusvara = true) {
    std::string res;
    size_t i = 0;
    size_t n = word.length();
    bool prevWasConsonant = false;
    bool firstVowel = true;

    while (i < n) {
        // Compound morpheme prefix check: e.g. "kul" in "kulsrehstha", "kuldeep" -> "कुल..."
        if (i == 0 && n > 4 && startsWith(word, 0, "kul", true)) {
            char nextC = static_cast<char>(std::tolower(static_cast<unsigned char>(word[3])));
            if (nextC != 'a' && nextC != 'e' && nextC != 'i' && nextC != 'o' && nextC != 'u') {
                res += "कुल";
                i = 3;
                prevWasConsonant = false;
                firstVowel = false;
                continue;
            }
        } else if (i == 0 && n > 5 && startsWith(word, 0, "raj", true)) {
            char nextC = static_cast<char>(std::tolower(static_cast<unsigned char>(word[3])));
            if (nextC != 'a' && nextC != 'e' && nextC != 'i' && nextC != 'o' && nextC != 'u') {
                res += "राज";
                i = 3;
                prevWasConsonant = false;
                firstVowel = false;
                continue;
            }
        }

        // 0. Devanagari Numerals & Punctuation
        if (word[i] >= '0' && word[i] <= '9') {
            static const char *DEV_DIGITS[] = {"०", "१", "२", "३", "४", "५", "६", "७", "८", "९"};
            res += DEV_DIGITS[word[i] - '0'];
            i++;
            prevWasConsonant = false;
            continue;
        }
        if (startsWith(word, i, "||")) {
            res += "॥";
            i += 2;
            prevWasConsonant = false;
            continue;
        }
        if (word[i] == '|') {
            res += "।";
            i++;
            prevWasConsonant = false;
            continue;
        }

        // Sacred symbols phonetic rules (Om, Swastik)
        if (i == 0 && (startsWith(word, 0, "om", true) || startsWith(word, 0, "aum", true)) &&
            (n == 2 || (n == 3 && startsWith(word, 0, "aum", true)))) {
            res += "ॐ";
            i = n;
            prevWasConsonant = false;
            continue;
        }
        if (i == 0 && (word == "swastik" || word == "swastika" || word == "svastik" || word == "svastika")) {
            res += "卐";
            i = n;
            prevWasConsonant = false;
            continue;
        }

        // Explicit Visarga: 'H' (synthetic final aH) or ':'
        if (word[i] == 'H' || word[i] == ':') {
            res += "ः";
            i++;
            prevWasConsonant = false;
            continue;
        }

        // Explicit Anusvara: 'M' (synthetic final aM)
        if (word[i] == 'M') {
            res += "ं";
            i++;
            prevWasConsonant = false;
            continue;
        }

        // Explicit Chandrabindu: '.n', '~n', '~m'
        if (startsWith(word, i, ".n") || startsWith(word, i, "~n") || startsWith(word, i, "~m")) {
            res += "ँ";
            i += 2;
            prevWasConsonant = false;
            continue;
        }

        // 1. Advanced Nasalization Check:
        // Chandrabindu checking for words ending with "aan"
        if (i + 3 == n && startsWith(word, i, "aan")) {
            if (prevWasConsonant) res += "ाँ";
            else res += "आँ";
            i += 3;
            prevWasConsonant = false;
            continue;
        }

        // 2. Double Consonant Handling (दित्व व्यंजन):
        // Detect patterns like 'cc', 'cch', 'tt', 'dd', 'pp', 'bb', 'mm', 'nn', 'll', 'ss', 'kk', 'gg', 'jj'
        if (i + 1 < n && std::tolower(static_cast<unsigned char>(word[i])) == std::tolower(static_cast<unsigned char>(word[i + 1]))) {
            char dChar = static_cast<char>(std::tolower(static_cast<unsigned char>(word[i])));
            std::string dConsonant;
            bool handledDouble = false;

            if (dChar == 'k') dConsonant = "क";
            else if (dChar == 'g') dConsonant = "ग";
            else if (dChar == 'c') {
                if (i + 2 < n && std::tolower(static_cast<unsigned char>(word[i + 2])) == 'h') {
                    // "cch" -> "च्छ"
                    if (prevWasConsonant) res += HALANT;
                    res += "च्छ";
                    i += 3;
                    prevWasConsonant = true;
                    continue;
                }
                dConsonant = "च";
            } else if (dChar == 'j') dConsonant = "ज";
            else if (dChar == 't') {
                dConsonant = (retroflexMode == 1) ? "ट" : "त";
            } else if (dChar == 'd') {
                dConsonant = (retroflexMode == 1) ? "ड" : "द";
            } else if (dChar == 'p') dConsonant = "प";
            else if (dChar == 'b') dConsonant = "ब";
            else if (dChar == 'm') dConsonant = "म";
            else if (dChar == 'n') dConsonant = (retroflexMode == 1) ? "ण" : "न";
            else if (dChar == 'l') dConsonant = "ल";
            else if (dChar == 's') dConsonant = "स";
            else if (dChar == 'z') dConsonant = "ज़";

            if (!dConsonant.empty()) {
                if (prevWasConsonant) res += HALANT;
                res += dConsonant + HALANT + dConsonant;
                i += 2;
                prevWasConsonant = true;
                handledDouble = true;
            }
            if (handledDouble) continue;
        }

        // 3. Anusvara checking: 'n' or 'm' MUST be preceded by a vowel
        if ((word[i] == 'n' || word[i] == 'm') && (i + 1 <= n)) {
            if (i > 0) {
                char prevChar = static_cast<char>(std::tolower(static_cast<unsigned char>(word[i - 1])));
                bool prevIsVowel = (prevChar == 'a' || prevChar == 'e' || prevChar == 'i' ||
                                    prevChar == 'o' || prevChar == 'u');

                if (prevIsVowel) {
                    if (i + 1 == n) {
                        // Word ends in vowel + n/m (e.g. hain, main, nahin, kyun vs din, sun, gun, son)
                        if (enableFinalAnusvara &&
                            (prevChar == 'i' || prevChar == 'e' || prevChar == 'u' || prevChar == 'o')) {
                            res += "ं";
                            i++;
                            prevWasConsonant = false;
                            continue;
                        }
                    } else {
                        // Internal vowel + n/m before consonant (e.g. chandan, sant, mangal, pandit)
                        char nextChar = static_cast<char>(std::tolower(static_cast<unsigned char>(word[i + 1])));
                        if (nextChar != 'a' && nextChar != 'e' && nextChar != 'i' &&
                            nextChar != 'o' && nextChar != 'u' && nextChar != 'y') {
                            if (retroflexMode == 0 || retroflexMode == 2) {
                                res += "ं";
                                i++;
                                prevWasConsonant = false;
                                continue;
                            }
                        }
                    }
                }
            }
        }

        // 4. Multi-character Consonant Matches
        std::string consVal;
        size_t consLen = 0;

        // Sanskrit retroflex sibilant clusters:
        // 'shth' -> 'ष्ठ' (e.g. shreshtha -> श्रेष्ठ, jyeshtha -> ज्येष्ठ, varishtha -> वरिष्ठ)
        // 'hsth' -> 'ष्ठ' (metathesis in fast typing, e.g. srehstha -> श्रेष्ठ, kulsrehstha -> कुलश्रेष्ठ)
        if (startsWith(word, i, "shth", true) || startsWith(word, i, "hsth", true)) {
            consVal = "ष्ठ";
            consLen = 4;
        }
        // 'sht' -> 'ष्ट' (e.g. kashta -> कष्ट, drishti -> दृष्टि, bhrashta -> भ्रष्ट)
        // 'hst' -> 'ष्ट' (metathesis in fast typing)
        else if (startsWith(word, i, "sht", true) || startsWith(word, i, "hst", true)) {
            consVal = "ष्ट";
            consLen = 3;
        }
        else if (startsWith(word, i, "shh", true)) { consVal = "ष"; consLen = 3; }
        else if (startsWith(word, i, "ksh", true)) { consVal = "क्ष"; consLen = 3; }
        else if (startsWith(word, i, "jny", true) || startsWith(word, i, "dny", true)) { consVal = "ज्ञ"; consLen = 3; }
        else if (startsWith(word, i, "chh", true)) { consVal = "छ"; consLen = 3; }
        else if (startsWith(word, i, "shr", true)) { consVal = "श्र"; consLen = 3; }
        else if (startsWith(word, i, "sre", true) || startsWith(word, i, "sri", true)) {
            // Common Sanskrit phonetic variant where 'sr' is typed for 'श्र' (e.g. sreshtha -> श्रेष्ठ, srehstha -> श्रेष्ठ, sri -> श्री)
            consVal = "श्र";
            consLen = 2; // matches 'sr'
        }
        else if (startsWith(word, i, "sth", true) && i > 0 && word[i - 1] == 'e') {
            // Sanskrit superlative ending: e.g. shrestha/srestha -> श्रेष्ठ/श्रेष्ठा
            consVal = "ष्ठ";
            consLen = 3;
        }
        else if (startsWith(word, i, "kh", true)) {
            consVal = (retroflexMode == 2) ? "ख़" : "ख";
            consLen = 2;
        }
        else if (startsWith(word, i, "gh", true)) {
            consVal = (retroflexMode == 2) ? "ग़" : "घ";
            consLen = 2;
        }
        else if (startsWith(word, i, "ch", true)) { consVal = "च"; consLen = 2; }
        else if (startsWith(word, i, "jh", true) || startsWith(word, i, "zh", true)) { consVal = "झ"; consLen = 2; }
        else if (startsWith(word, i, "th", true)) {
            consVal = (retroflexMode == 1) ? "ठ" : "थ";
            consLen = 2;
        }
        else if (startsWith(word, i, "dh", true)) {
            if (retroflexMode == 2 && i > 0) consVal = "ढ़";
            else if (retroflexMode == 1) consVal = "ढ";
            else consVal = "ध";
            consLen = 2;
        }
        else if (startsWith(word, i, "ph", true)) { consVal = "फ"; consLen = 2; }
        else if (startsWith(word, i, "bh", true)) { consVal = "भ"; consLen = 2; }
        else if (startsWith(word, i, "sh", true)) { consVal = "श"; consLen = 2; }
        else if (!schwaInsertion && startsWith(word, i, "gy", true)) { consVal = "ज्ञ"; consLen = 2; }
        else if (startsWith(word, i, "tr", true)) { consVal = "त्र"; consLen = 2; }
        else if (startsWith(word, i, "wh", true)) { consVal = "व"; consLen = 2; }
        else if (startsWith(word, i, "ng", true)) { consVal = "ङ"; consLen = 2; }

        // 5. Single-character Consonant Matches (input is lowercased except synthetic 'H'/'M')
        if (consLen == 0) {
            char ch = word[i];
            if (ch == 't') {
                consVal = (retroflexMode == 1) ? "ट" : "त";
                consLen = 1;
            }
            else if (ch == 'd') {
                if (retroflexMode == 2 && i > 0 && i + 1 < n) consVal = "ड़";
                else if (retroflexMode == 1) consVal = "ड";
                else consVal = "द";
                consLen = 1;
            }
            else if (ch == 'n') {
                consVal = (retroflexMode == 1) ? "ण" : "न";
                consLen = 1;
            }
            else if (ch == 'k' || ch == 'c') { consVal = "क"; consLen = 1; }
            else if (ch == 'g') { consVal = "ग"; consLen = 1; }
            else if (ch == 'j') { consVal = "ज"; consLen = 1; }
            else if (ch == 'z') { consVal = "ज़"; consLen = 1; }
            else if (ch == 'p') { consVal = "प"; consLen = 1; }
            else if (ch == 'f') { consVal = "फ़"; consLen = 1; }
            else if (ch == 'b') { consVal = "ब"; consLen = 1; }
            else if (ch == 'm') { consVal = "म"; consLen = 1; }
            else if (ch == 'y') { consVal = "य"; consLen = 1; }
            else if (ch == 'r') { consVal = "र"; consLen = 1; }
            else if (ch == 'l') { consVal = "ल"; consLen = 1; }
            else if (ch == 'v' || ch == 'w') { consVal = "व"; consLen = 1; }
            else if (ch == 's') { consVal = "स"; consLen = 1; }
            else if (ch == 'h') { consVal = "ह"; consLen = 1; }
            else if (ch == 'q') { consVal = "क़"; consLen = 1; }
            else if (ch == 'x') { consVal = "क्स"; consLen = 1; }
        }

        if (consLen > 0) {
            if (prevWasConsonant && !schwaInsertion) res += HALANT;
            res += consVal;
            i += consLen;
            prevWasConsonant = true;
            continue;
        }

        // 6. Vowel Matching
        std::string vInd;
        std::string vMat;
        size_t vLen = 0;

        if (startsWith(word, i, "aaa", true)) { vInd = "आ"; vMat = "ा"; vLen = 3; }
        else if (startsWith(word, i, "aau", true)) { vInd = "आउ"; vMat = "ाउ"; vLen = 3; }
        else if (startsWith(word, i, "aa", true)) {
            vInd = "आ"; vMat = "ा"; vLen = 2;
        }
        else if (startsWith(word, i, "ee", true) || startsWith(word, i, "ii", true)) {
            vInd = "ई"; vMat = "ी"; vLen = 2;
        }
        else if (startsWith(word, i, "oo", true) || startsWith(word, i, "uu", true)) {
            vInd = "ऊ"; vMat = "ू"; vLen = 2;
        }
        else if (startsWith(word, i, "ai", true) || startsWith(word, i, "ei", true)) {
            vInd = "ऐ"; vMat = "ै"; vLen = 2;
        }
        else if (startsWith(word, i, "au", true) || startsWith(word, i, "ou", true)) {
            vInd = "औ"; vMat = "ौ"; vLen = 2;
        }
        else if (word[i] == 'a') {
            vInd = "अ"; vMat = ""; vLen = 1;
        }
        else if (word[i] == 'i') {
            vInd = "इ"; vMat = "ि"; vLen = 1;
        }
        else if (word[i] == 'u') {
            vInd = "उ"; vMat = "ु"; vLen = 1;
        }
        else if (word[i] == 'e') {
            vInd = "ए"; vMat = "े"; vLen = 1;
        }
        else if (word[i] == 'o') {
            vInd = "ओ"; vMat = "ो"; vLen = 1;
        }

        if (vLen > 0) {
            bool isEnd = (i + vLen == n);
            if (prevWasConsonant) {
                if (vLen == 1 && word[i] == 'a') {
                    bool followedByVowel = (i + 1 < n && (word[i + 1] == 'o' || word[i + 1] == 'e'));
                    if (isEnd && endAIsAa) {
                        res += "ा";
                    } else if (followedByVowel) {
                        res += "ा";
                    } else if (firstVowel && firstAIsAa) {
                        res += "ा";
                    }
                } else if (vLen == 1 && word[i] == 'i' && isEnd && endIIsEe) {
                    res += "ी";
                } else {
                    res += vMat;
                }
            } else {
                if (vLen == 1 && word[i] == 'a' && isEnd && endAIsAa) {
                    res += "आ";
                } else if (vLen == 1 && word[i] == 'i' && isEnd && endIIsEe) {
                    res += "ई";
                } else {
                    res += vInd;
                }
            }
            firstVowel = false;
            i += vLen;
            prevWasConsonant = false;
            continue;
        }

        // Unrecognized characters
        res += word[i];
        i++;
        prevWasConsonant = false;
    }

    if (forceFinalHalant && prevWasConsonant) {
        res += HALANT;
    }

    return res;
}

std::vector<std::string> transliterateHindi(const std::string &word,
                                            int maxCandidates) {
    if (word.empty() || maxCandidates <= 0) return {};

    std::vector<std::string> candidates;

    auto addCandidate = [&](const std::string &cand) {
        if (cand.empty() || isDisallowedAsciiCandidate(cand)) return;
        if (std::find(candidates.begin(), candidates.end(), cand) == candidates.end()) {
            candidates.push_back(cand);
        }
    };

    std::string lowerWord = word;
    std::transform(lowerWord.begin(), lowerWord.end(), lowerWord.begin(),
                   [](unsigned char c) { return std::tolower(c); });

    // Handle Purely Numeric Inputs
    bool allDigits = !lowerWord.empty() && std::all_of(lowerWord.begin(), lowerWord.end(), [](unsigned char c) { return std::isdigit(c); });
    if (allDigits) {
        std::string devDigits = transliterateDevanagari(lowerWord, 0, false, false, false, false, false);
        addCandidate(devDigits);
        addCandidate(lowerWord);
        if (static_cast<int>(candidates.size()) > maxCandidates) {
            candidates.resize(maxCandidates);
        }
        return candidates;
    }

    // Handle Explicit Trailing Halant Marker (e.g. "k.", "t.", "sat.", "shriman.", "k~", "k\")
    bool hasTrailingHalantMarker = (lowerWord.length() >= 2 && (lowerWord.back() == '.' || lowerWord.back() == '~' || lowerWord.back() == '\\'));
    std::string cleanWord = hasTrailingHalantMarker ? lowerWord.substr(0, lowerWord.length() - 1) : lowerWord;
    if (hasTrailingHalantMarker) {
        std::string v_forced_halant = transliterateDevanagari(cleanWord, 0, false, false, false, false, true);
        std::string v_no_halant = transliterateDevanagari(cleanWord, 0, false, false, false, false, false);
        addCandidate(v_forced_halant);
        addCandidate(v_no_halant);
        if (static_cast<int>(candidates.size()) > maxCandidates) {
            candidates.resize(maxCandidates);
        }
        return candidates;
    }

    // Pure Multi-Candidate Barahkhadi Rule Variations (lowercase input preserves sentence-case & ALL-CAPS)
    bool endsWithAh = (lowerWord.length() > 2 && lowerWord.substr(lowerWord.length() - 2) == "ah");
    if (endsWithAh) {
        std::string visargaWord = lowerWord.substr(0, lowerWord.length() - 2) + "aH";
        addCandidate(transliterateDevanagari(visargaWord, 0, false, false, false, false, false));
    }

    bool endsWithAm = (lowerWord.length() > 2 && lowerWord.substr(lowerWord.length() - 2) == "am");
    if (endsWithAm) {
        std::string anusvaraWord = lowerWord.substr(0, lowerWord.length() - 2) + "aM";
        addCandidate(transliterateDevanagari(anusvaraWord, 0, false, false, false, false, false));
        addCandidate(transliterateDevanagari(lowerWord, 0, false, false, false, false, true));
    }

    bool endsWithSingleA = (lowerWord.length() > 2 &&
                            lowerWord.back() == 'a' &&
                            lowerWord[lowerWord.length() - 2] != 'a');

    int vowelsBeforeEnd = 0;
    for (size_t k = 0; k + 1 < lowerWord.length(); ++k) {
        char lc = lowerWord[k];
        if (lc == 'a' || lc == 'e' || lc == 'i' || lc == 'o' || lc == 'u') {
            vowelsBeforeEnd++;
        }
    }

    static const std::vector<std::string> SANSKRIT_CLUSTERS = {
        "pr", "tr", "br", "dr", "gr", "shr", "sw", "st", "sp", "sk", "sn",
        "dhy", "ty", "vy", "ny", "jy", "py", "ky", "ksh", "shh"
    };
    bool startsWithSanskritCluster = false;
    for (const auto &cluster : SANSKRIT_CLUSTERS) {
        if (lowerWord.rfind(cluster, 0) == 0) {
            startsWithSanskritCluster = true;
            break;
        }
    }

    char lastChar = cleanWord.back();
    bool endsInConsonant = (lastChar != 'a' && lastChar != 'e' && lastChar != 'i' && lastChar != 'o' && lastChar != 'u');

    // Detect word-final single vowel (i/u/o/e) + n/m (e.g. din, sun, gun, bin, son, don, pun)
    bool endsWithFinalNasal = (lowerWord.length() >= 3 &&
                               (lowerWord.back() == 'n' || lowerWord.back() == 'm') &&
                               (lowerWord[lowerWord.length() - 2] == 'i' ||
                                lowerWord[lowerWord.length() - 2] == 'e' ||
                                lowerWord[lowerWord.length() - 2] == 'u' ||
                                lowerWord[lowerWord.length() - 2] == 'o'));
    bool endsWithDiphthongNasal = false;
    if (endsWithFinalNasal && lowerWord.length() >= 3) {
        char beforeV = lowerWord[lowerWord.length() - 3];
        endsWithDiphthongNasal = (beforeV == 'a' || beforeV == 'e' || beforeV == 'i' || beforeV == 'o' || beforeV == 'u');
    }

    // Compute candidate variants lazily and stop once maxCandidates are collected.
    auto addLazy = [&](auto &&fn) {
        if (static_cast<int>(candidates.size()) >= maxCandidates) {
            return;
        }
        std::string val = fn();
        if (!val.empty()) {
            addCandidate(val);
        }
    };
    auto v_halant = [&]() {
        return endsInConsonant ? transliterateDevanagari(cleanWord, 0, false, false, false, false, true) : std::string();
    };
    auto v_std = [&]() { return transliterateDevanagari(lowerWord, 0, true, true, false, false); };
    auto v_schwa_aa = [&]() { return transliterateDevanagari(lowerWord, 0, true, true, false, true); };
    auto v_final_del = [&]() { return transliterateDevanagari(lowerWord, 0, false, true, false, false); };
    auto v_final_del_long = [&]() { return transliterateDevanagari(lowerWord, 0, false, true, true, false); };
    auto v_schwa_del = [&]() { return transliterateDevanagari(lowerWord, 0, false, true, false, true); };
    auto v_retro = [&]() { return transliterateDevanagari(lowerWord, 1, true, true, false, false); };
    auto v_nukta = [&]() { return transliterateDevanagari(lowerWord, 2, true, true, false, false); };
    auto v_first_long = [&]() { return transliterateDevanagari(lowerWord, 0, true, false, true, false); };
    auto v_short = [&]() { return transliterateDevanagari(lowerWord, 0, false, false, false, false); };

    bool hasIntervocalicD = false;
    for (size_t k = 1; k + 1 < lowerWord.length(); ++k) {
        if (lowerWord[k] == 'd') {
            char p = lowerWord[k - 1];
            char n = lowerWord[k + 1];
            bool prevV = (p == 'a' || p == 'e' || p == 'i' || p == 'o' || p == 'u');
            bool nextV = (n == 'a' || n == 'e' || n == 'i' || n == 'o' || n == 'u');
            if (prevV && nextV) {
                hasIntervocalicD = true;
                break;
            }
        }
    }

    const bool usePlainNasal = (!endsWithSingleA && !hasIntervocalicD && !startsWithSanskritCluster && endsWithFinalNasal);
    auto v_plain_nasal = [&]() {
        return usePlainNasal ? transliterateDevanagari(lowerWord, 0, true, true, false, false, false, false) : std::string();
    };
    auto v_plain_nasal_schwa = [&]() {
        return (usePlainNasal && !endsWithDiphthongNasal)
            ? transliterateDevanagari(lowerWord, 0, true, true, false, true, false, false)
            : std::string();
    };

    if (endsWithSingleA) {
        if (hasIntervocalicD) {
            // Hindi words with intervocalic flapped 'd' ending in -a (thoda -> थोड़ा, bada -> बड़ा)
            addLazy(v_nukta);
            addLazy(v_std);
            addLazy(v_retro);
            addLazy(v_schwa_aa);
            addLazy(v_final_del);
        } else if (vowelsBeforeEnd > 0) {
            // Sanskrit/Hindi loanwords ending with schwa 'a' (yoga, karma, shiva, ashoka, rama, dharma, kulsrehstha, shreshtha)
            addLazy(v_final_del);
            if (lowerWord.length() <= 5 && (lowerWord[1] == 'a' || lowerWord[0] == 'a')) {
                addLazy(v_final_del_long);
            }
            addLazy(v_std);
            addLazy(v_schwa_aa);
            addLazy(v_retro);
            addLazy(v_nukta);
            addLazy(v_first_long);
        } else {
            // Hinglish vowel-omitted words ending in 'a' (rha -> रहा, lga -> लगा, pta -> पता, gya -> गया)
            addLazy(v_schwa_aa);
            addLazy(v_schwa_del);
            addLazy(v_std);
            addLazy(v_final_del);
            addLazy(v_retro);
            addLazy(v_nukta);
        }
    } else {
        if (hasIntervocalicD) {
            // Hindi words with intervocalic flapped 'd' not ending in -a (thodi -> थोड़ी, thode -> थोड़े, gadi -> गाड़ी)
            addLazy(v_nukta);
            addLazy(v_std);
            addLazy(v_retro);
            addLazy(v_schwa_aa);
            addLazy(v_halant);
        } else if (startsWithSanskritCluster) {
            // True Sanskrit clusters: priya -> प्रिया, prem -> प्रेम, swagat -> स्वागत, dhyan -> ध्यान
            addLazy(v_std);
            addLazy(v_schwa_aa);
            addLazy(v_halant);
            addLazy(v_retro);
            addLazy(v_nukta);
            addLazy(v_first_long);
        } else {
            // Hinglish contractions & standard words
            if (usePlainNasal && !endsWithDiphthongNasal) {
                // Prefer plain 'न'/'म' for words like din -> दिन, sun -> सुन, gun -> गुन, lahsun -> लहसुन
                addLazy(v_plain_nasal_schwa);
                addLazy(v_plain_nasal);
            }
            addLazy(v_schwa_aa);
            addLazy(v_schwa_del);
            addLazy(v_std);
            if (usePlainNasal && endsWithDiphthongNasal) {
                addLazy(v_plain_nasal);
            }
            addLazy(v_halant);
            addLazy(v_retro);
            addLazy(v_nukta);
            addLazy(v_first_long);
            addLazy(v_short);
        }
    }

    if (static_cast<int>(candidates.size()) > maxCandidates) {
        candidates.resize(maxCandidates);
    }

    return candidates;
}

} // namespace akshar::rules
