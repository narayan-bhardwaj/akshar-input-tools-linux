#include "barahkhadi.h"
#include "languages.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace akshar {

static const char *HALANT = "्";

BarahkhadiEngine::BarahkhadiEngine() = default;

static bool startsWith(const std::string &str, size_t pos, const std::string &prefix, bool ignoreCase = false) {
    if (pos + prefix.length() > str.length()) return false;
    for (size_t i = 0; i < prefix.length(); ++i) {
        char c1 = str[pos + i];
        char c2 = prefix[i];
        if (ignoreCase) {
            if (std::tolower(static_cast<unsigned char>(c1)) != std::tolower(static_cast<unsigned char>(c2))) return false;
        } else {
            if (c1 != c2) return false;
        }
    }
    return true;
}

std::string BarahkhadiEngine::transliterateDevanagari(const std::string &word,
                                                      int retroflexMode,
                                                      bool endAIsAa,
                                                      bool endIIsEe,
                                                      bool firstAIsAa,
                                                      bool schwaInsertion,
                                                      bool forceFinalHalant) {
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
            }
        } else if (i == 0 && n > 5 && startsWith(word, 0, "raj", true)) {
            char nextC = static_cast<char>(std::tolower(static_cast<unsigned char>(word[3])));
            if (nextC != 'a' && nextC != 'e' && nextC != 'i' && nextC != 'o' && nextC != 'u') {
                res += "राज";
                i = 3;
                prevWasConsonant = false;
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
        if (i == 0 && (startsWith(word, 0, "swastik", true) || startsWith(word, 0, "svastik", true)) &&
            (n == 7 || n == 8)) {
            res += "卐";
            i = n;
            prevWasConsonant = false;
            continue;
        }

        // Explicit Visarga: 'H' or ':'
        if (word[i] == 'H' || word[i] == ':') {
            res += "ः";
            i++;
            prevWasConsonant = false;
            continue;
        }

        // Suffix/internal Visarga: 'h' before 'k', 'p', 's'
        // Only valid after 'a', 'i', 'u' and not in metathesis 'hst' cluster
        if ((word[i] == 'h' || word[i] == 'H') && i > 0 && !prevWasConsonant) {
            char prevC = static_cast<char>(std::tolower(static_cast<unsigned char>(word[i - 1])));
            bool validVisargaVowel = (prevC == 'a' || prevC == 'i' || prevC == 'u');
            if (validVisargaVowel && i + 1 < n) {
                char nextC = static_cast<char>(std::tolower(static_cast<unsigned char>(word[i + 1])));
                bool isHstCluster = (nextC == 's' && i + 2 < n && (word[i + 2] == 't' || word[i + 2] == 'T'));
                if (!isHstCluster && (nextC == 'k' || nextC == 'p' || nextC == 's')) {
                    res += "ः";
                    i++;
                    prevWasConsonant = false;
                    continue;
                }
            }
        }

        // Explicit Anusvara: 'M'
        if (word[i] == 'M') {
            res += "ं";
            i++;
            prevWasConsonant = false;
            continue;
        }

        // Explicit Chandrabindu: '.n', '.N', '~n', '~m'
        if (startsWith(word, i, ".n") || startsWith(word, i, ".N") ||
            startsWith(word, i, "~n") || startsWith(word, i, "~m")) {
            res += "ँ";
            i += 2;
            prevWasConsonant = false;
            continue;
        }

        // 1. Advanced Nasalization Check:
        // Chandrabindu checking for words ending with "aan", "aahn", etc.
        if (i + 3 <= n && (word.substr(i, 3) == "aan" || word.substr(i, 3) == "Aan")) {
            if (i + 3 == n) {
                if (prevWasConsonant) res += "ाँ";
                else res += "आँ";
                i += 3;
                prevWasConsonant = false;
                continue;
            }
        }

        // 2. Double Consonant Handling (दित्व व्यंजन):
        // Detect patterns like 'cc', 'cch', 'tt', 'dd', 'pp', 'bb', 'mm', 'nn', 'll', 'ss', 'kk', 'gg', 'jj'
        if (i + 1 < n && std::tolower(static_cast<unsigned char>(word[i])) == std::tolower(static_cast<unsigned char>(word[i + 1]))) {
            char dChar = static_cast<char>(std::tolower(static_cast<unsigned char>(word[i])));
            std::string dConsonant = "";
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
                dConsonant = (retroflexMode == 1 || word[i] == 'T') ? "ट" : "त";
            } else if (dChar == 'd') {
                dConsonant = (retroflexMode == 1 || word[i] == 'D') ? "ड" : "द";
            } else if (dChar == 'p') dConsonant = "प";
            else if (dChar == 'b') dConsonant = "ब";
            else if (dChar == 'm') dConsonant = "म";
            else if (dChar == 'n') dConsonant = (retroflexMode == 1 || word[i] == 'N') ? "ण" : "न";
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
        if ((word[i] == 'n' || word[i] == 'm' || word[i] == 'N') && (i + 1 <= n)) {
            if (i > 0) {
                char prevChar = static_cast<char>(std::tolower(static_cast<unsigned char>(word[i - 1])));
                bool prevIsVowel = (prevChar == 'a' || prevChar == 'e' || prevChar == 'i' ||
                                    prevChar == 'o' || prevChar == 'u');

                if (prevIsVowel) {
                    if (i + 1 == n) {
                        // Word ends in vowel + n/m (e.g. hain, main, nahin, kyun)
                        if (prevChar == 'i' || prevChar == 'e' || prevChar == 'u' || prevChar == 'o') {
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
        std::string consVal = "";
        size_t consLen = 0;

        // Sanskrit retroflex sibilant clusters:
        // 'shth' -> 'ष्ठ' (e.g. shreshtha -> श्रेष्ठ, jyeshtha -> ज्येष्ठ, varishtha -> वरिष्ठ)
        // 'hsth' -> 'ष्ठ' (metathesis in fast typing, e.g. srehstha -> श्रेष्ठ, kulsrehstha -> कुलश्रेष्ठ)
        if (startsWith(word, i, "shth", true) || startsWith(word, i, "shTh") || startsWith(word, i, "hsth", true)) {
            consVal = "ष्ठ";
            consLen = 4;
        }
        // 'sht' -> 'ष्ट' (e.g. kashta -> कष्ट, drishti -> दृष्टि, bhrashta -> भ्रष्ट)
        // 'hst' -> 'ष्ट' (metathesis in fast typing)
        else if (startsWith(word, i, "sht", true) || startsWith(word, i, "shT") || startsWith(word, i, "hst", true)) {
            consVal = "ष्ट";
            consLen = 3;
        }
        else if (startsWith(word, i, "shh", true)) { consVal = "ष"; consLen = 3; }
        else if (startsWith(word, i, "ksh", true)) { consVal = "क्ष"; consLen = 3; }
        else if (startsWith(word, i, "jny", true) || startsWith(word, i, "dny", true)) { consVal = "ज्ञ"; consLen = 3; }
        else if (startsWith(word, i, "chh", true)) { consVal = "छ"; consLen = 3; }
        else if (startsWith(word, i, "shr", true)) { consVal = "श्र"; consLen = 3; }
        else if (startsWith(word, i, "sre", true) || startsWith(word, i, "sreh", true) ||
                 startsWith(word, i, "sri", true) || startsWith(word, i, "sree", true)) {
            // Common Sanskrit phonetic variant where 'sr' is typed for 'श्र' (e.g. sreshtha -> श्रेष्ठ, srehstha -> श्रेष्ठ, sri -> श्री)
            consVal = "श्र";
            consLen = 2; // matches 'sr'
        }
        else if (startsWith(word, i, "stha", true) && i > 0 && word[i - 1] == 'e') {
            // Sanskrit superlative ending: e.g. shrestha/srestha -> श्रेष्ठ
            consVal = "ष्ठ";
            consLen = 4;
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
        else if (startsWith(word, i, "Th")) { consVal = "ठ"; consLen = 2; }
        else if (startsWith(word, i, "th", true)) {
            consVal = (retroflexMode == 1) ? "ठ" : "थ";
            consLen = 2;
        }
        else if (startsWith(word, i, "Dh")) {
            consVal = (retroflexMode == 2) ? "ढ़" : "ढ";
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
        else if (startsWith(word, i, "Sh")) { consVal = "ष"; consLen = 2; }
        else if (startsWith(word, i, "sh", true)) { consVal = "श"; consLen = 2; }
        else if (!schwaInsertion && startsWith(word, i, "gy", true)) { consVal = "ज्ञ"; consLen = 2; }
        else if (startsWith(word, i, "tr", true)) { consVal = "त्र"; consLen = 2; }
        else if (startsWith(word, i, "wh", true)) { consVal = "व"; consLen = 2; }
        else if (startsWith(word, i, "ng", true)) { consVal = "ङ"; consLen = 2; }

        // 5. Single-character Consonant Matches
        if (consLen == 0) {
            char ch = word[i];
            if (ch == 'T') { consVal = "ट"; consLen = 1; }
            else if (ch == 't') {
                consVal = (retroflexMode == 1) ? "ट" : "त";
                consLen = 1;
            }
            else if (ch == 'D') { consVal = (retroflexMode == 2) ? "ड़" : "ड"; consLen = 1; }
            else if (ch == 'd') {
                if (retroflexMode == 2 && i > 0 && i + 1 < n) consVal = "ड़";
                else if (retroflexMode == 1) consVal = "ड";
                else consVal = "द";
                consLen = 1;
            }
            else if (ch == 'N') { consVal = "ण"; consLen = 1; }
            else if (ch == 'n') {
                consVal = (retroflexMode == 1) ? "ण" : "न";
                consLen = 1;
            }
            else if (ch == 'k' || ch == 'c' || ch == 'K' || ch == 'C') { consVal = "क"; consLen = 1; }
            else if (ch == 'g' || ch == 'G') { consVal = "ग"; consLen = 1; }
            else if (ch == 'j' || ch == 'J') { consVal = "ज"; consLen = 1; }
            else if (ch == 'z' || ch == 'Z') { consVal = "ज़"; consLen = 1; }
            else if (ch == 'p' || ch == 'P') { consVal = "प"; consLen = 1; }
            else if (ch == 'f' || ch == 'F') { consVal = "फ़"; consLen = 1; }
            else if (ch == 'b' || ch == 'B') { consVal = "ब"; consLen = 1; }
            else if (ch == 'm' || ch == 'M') { consVal = "म"; consLen = 1; }
            else if (ch == 'y' || ch == 'Y') { consVal = "य"; consLen = 1; }
            else if (ch == 'r' || ch == 'R') {
                if (retroflexMode == 2 && ch == 'R') consVal = "ड़";
                else consVal = "र";
                consLen = 1;
            }
            else if (ch == 'l' || ch == 'L') { consVal = "ल"; consLen = 1; }
            else if (ch == 'v' || ch == 'V' || ch == 'w' || ch == 'W') { consVal = "व"; consLen = 1; }
            else if (ch == 's' || ch == 'S') { consVal = "स"; consLen = 1; }
            else if (ch == 'h' || ch == 'H') { consVal = "ह"; consLen = 1; }
            else if (ch == 'q' || ch == 'Q') { consVal = "क़"; consLen = 1; }
            else if (ch == 'x' || ch == 'X') { consVal = "क्स"; consLen = 1; }
        }

        if (consLen > 0) {
            if (prevWasConsonant && !schwaInsertion) res += HALANT;
            res += consVal;
            i += consLen;
            prevWasConsonant = true;
            continue;
        }

        // 6. Vowel Matching
        std::string vInd = "";
        std::string vMat = "";
        size_t vLen = 0;

        if (startsWith(word, i, "aaa", true)) { vInd = "आ"; vMat = "ा"; vLen = 3; }
        else if (startsWith(word, i, "aau", true)) { vInd = "आउ"; vMat = "ाउ"; vLen = 3; }
        else if (startsWith(word, i, "aa", true) || word[i] == 'A') {
            vInd = "आ"; vMat = "ा";
            vLen = (word[i] == 'A') ? 1 : 2;
        }
        else if (startsWith(word, i, "ee", true) || startsWith(word, i, "ii", true) || word[i] == 'I') {
            vInd = "ई"; vMat = "ी";
            vLen = (word[i] == 'I') ? 1 : 2;
        }
        else if (startsWith(word, i, "oo", true) || startsWith(word, i, "uu", true) || word[i] == 'U') {
            vInd = "ऊ"; vMat = "ू";
            vLen = (word[i] == 'U') ? 1 : 2;
        }
        else if (startsWith(word, i, "ai", true) || startsWith(word, i, "ei", true)) {
            vInd = "ऐ"; vMat = "ै"; vLen = 2;
        }
        else if (startsWith(word, i, "au", true) || startsWith(word, i, "ou", true)) {
            vInd = "औ"; vMat = "ौ"; vLen = 2;
        }
        else if (startsWith(word, i, "ri", true) || startsWith(word, i, "ru", true)) {
            vInd = "ऋ"; vMat = "ृ"; vLen = 2;
        }
        else if (word[i] == 'a' || word[i] == 'A') {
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
                if (word.substr(i, vLen) == "a") {
                    bool followedByVowel = (i + 1 < n && (word[i + 1] == 'o' || word[i + 1] == 'e' || word[i + 1] == 'i' || word[i + 1] == 'u'));
                    if (isEnd && endAIsAa) {
                        res += "ा";
                    } else if (followedByVowel) {
                        res += "ा";
                    } else if (firstVowel && firstAIsAa) {
                        res += "ा";
                    } else {
                        // Inherent vowel, omit matra
                    }
                } else if (word.substr(i, vLen) == "i" && isEnd && endIIsEe) {
                    res += "ी";
                } else {
                    res += vMat;
                }
            } else {
                if (word.substr(i, vLen) == "a" && isEnd && endAIsAa) {
                    res += "आ";
                } else if (word.substr(i, vLen) == "i" && isEnd && endIIsEe) {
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

std::string BarahkhadiEngine::transliterateUrdu(const std::string &word) {
    std::string res;
    size_t i = 0;
    size_t n = word.length();

    while (i < n) {
        if (startsWith(word, i, "kh", true)) { res += "خ"; i += 2; }
        else if (startsWith(word, i, "gh", true)) { res += "غ"; i += 2; }
        else if (startsWith(word, i, "ch", true)) { res += "چ"; i += 2; }
        else if (startsWith(word, i, "sh", true)) { res += "ش"; i += 2; }
        else if (startsWith(word, i, "th", true)) { res += "تھ"; i += 2; }
        else if (startsWith(word, i, "dh", true)) { res += "دھ"; i += 2; }
        else if (startsWith(word, i, "bh", true)) { res += "بھ"; i += 2; }
        else if (startsWith(word, i, "ph", true)) { res += "پھ"; i += 2; }
        else if (startsWith(word, i, "aa", true) || word[i] == 'A') {
            res += (i == 0) ? "آ" : "ا";
            i += (word[i] == 'A') ? 1 : 2;
        }
        else if (startsWith(word, i, "ee", true) || startsWith(word, i, "ii", true)) { res += "ی"; i += 2; }
        else if (startsWith(word, i, "oo", true) || startsWith(word, i, "uu", true)) { res += "و"; i += 2; }
        else {
            char c = word[i];
            char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (c == 'T') res += "ٹ";
            else if (c == 'D') res += "ڈ";
            else if (c == 'R') res += "ڑ";
            else if (lower == 'a') res += (i == 0) ? "ا" : "";
            else if (lower == 'b') res += "ب";
            else if (lower == 'p') res += "پ";
            else if (lower == 't') res += "ت";
            else if (lower == 's') res += "س";
            else if (lower == 'j') res += "ज";
            else if (lower == 'h') res += "ہ";
            else if (lower == 'd') res += "د";
            else if (lower == 'z') res += "ز";
            else if (lower == 'r') res += "ر";
            else if (lower == 'f') res += "ف";
            else if (lower == 'q') res += "ق";
            else if (lower == 'k') res += "ک";
            else if (lower == 'g') res += "گ";
            else if (lower == 'l') res += "ل";
            else if (lower == 'm') res += "م";
            else if (lower == 'n') res += (i + 1 == n) ? "ں" : "ن";
            else if (lower == 'w' || lower == 'v' || lower == 'o' || lower == 'u') res += "و";
            else if (lower == 'y' || lower == 'i' || lower == 'e') res += "ی";
            else res += c;
            i++;
        }
    }

    return res;
}

std::string BarahkhadiEngine::convertScript(const std::string &devanagariText, const std::string &lang) {
    int offset = 0;
    bool isTamil = (lang == "ta" || lang.find("ta-") == 0);

    if (lang == "hi" || lang == "mr" || lang == "ne" || lang == "sa" || lang.find("hi-") == 0) {
        return devanagariText;
    } else if (lang == "bn" || lang.find("bn-") == 0) {
        offset = 0x0080;
    } else if (lang == "pa" || lang.find("pa-") == 0) {
        offset = 0x0100;
    } else if (lang == "gu" || lang.find("gu-") == 0) {
        offset = 0x0180;
    } else if (lang == "or" || lang.find("or-") == 0) {
        offset = 0x0200;
    } else if (isTamil) {
        offset = 0x0280;
    } else if (lang == "te" || lang.find("te-") == 0) {
        offset = 0x0300;
    } else if (lang == "kn" || lang.find("kn-") == 0) {
        offset = 0x0380;
    } else if (lang == "ml" || lang.find("ml-") == 0) {
        offset = 0x0400;
    } else {
        return devanagariText;
    }

    std::string out;
    size_t idx = 0;
    while (idx < devanagariText.length()) {
        unsigned char c = devanagariText[idx];
        uint32_t codepoint = 0;
        size_t cLen = 1;

        if ((c & 0x80) == 0) {
            codepoint = c;
            cLen = 1;
        } else if ((c & 0xE0) == 0xC0) {
            codepoint = ((c & 0x1F) << 6) | (devanagariText[idx + 1] & 0x3F);
            cLen = 2;
        } else if ((c & 0xF0) == 0xE0) {
            codepoint = ((c & 0x0F) << 12) | ((devanagariText[idx + 1] & 0x3F) << 6) | (devanagariText[idx + 2] & 0x3F);
            cLen = 3;
        } else if ((c & 0xF8) == 0xF0) {
            codepoint = ((c & 0x07) << 18) | ((devanagariText[idx + 1] & 0x3F) << 12) | ((devanagariText[idx + 2] & 0x3F) << 6) | (devanagariText[idx + 3] & 0x3F);
            cLen = 4;
        }

        if (codepoint >= 0x0900 && codepoint <= 0x097F) {
            if (isTamil) {
                if (codepoint == 0x0916 || codepoint == 0x0917 || codepoint == 0x0918) codepoint = 0x0915;
                else if (codepoint == 0x091B || codepoint == 0x091D) codepoint = 0x091A;
                else if (codepoint == 0x0920 || codepoint == 0x0921 || codepoint == 0x0922) codepoint = 0x091F;
                else if (codepoint == 0x0925 || codepoint == 0x0926 || codepoint == 0x0927) codepoint = 0x0924;
                else if (codepoint == 0x092B || codepoint == 0x092C || codepoint == 0x092D) codepoint = 0x092A;
                else if (codepoint == 0x0936 || codepoint == 0x0937) codepoint = 0x0938;
            }

            uint32_t targetCp = codepoint + offset;
            if (targetCp <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | (targetCp >> 6)));
                out.push_back(static_cast<char>(0x80 | (targetCp & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xE0 | (targetCp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((targetCp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (targetCp & 0x3F)));
            }
        } else {
            for (size_t b = 0; b < cLen && (idx + b) < devanagariText.length(); ++b) {
                out.push_back(devanagariText[idx + b]);
            }
        }
        idx += cLen;
    }

    return out;
}

std::vector<std::string> BarahkhadiEngine::transliterate(const std::string &lang,
                                                         const std::string &word,
                                                         int maxCandidates) {
    if (word.empty()) return {};

    std::vector<std::string> candidates;

    auto addCandidate = [&](const std::string &cand) {
        if (cand.empty()) return;
        std::string scriptText = (lang == "ur" || lang.find("ur-") == 0) ? cand : convertScript(cand, lang);
        if (isDisallowedAsciiCandidate(scriptText)) return;
        if (std::find(candidates.begin(), candidates.end(), scriptText) == candidates.end()) {
            candidates.push_back(scriptText);
        }
    };

    std::string lowerWord = word;
    std::transform(lowerWord.begin(), lowerWord.end(), lowerWord.begin(),
                   [](unsigned char c) { return std::tolower(c); });

    // Handle Purely Numeric Inputs
    bool allDigits = !word.empty() && std::all_of(word.begin(), word.end(), [](unsigned char c) { return std::isdigit(c); });
    if (allDigits) {
        std::string devDigits = transliterateDevanagari(word, 0, false, false, false, false, false);
        addCandidate(devDigits);
        addCandidate(word);
        return candidates;
    }

    // Handle Explicit Trailing Halant Marker (e.g. "k.", "t.", "sat.", "shriman.")
    bool hasTrailingHalantMarker = (word.length() >= 2 && (word.back() == '.' || word.back() == '~' || word.back() == '\\'));
    std::string cleanWord = hasTrailingHalantMarker ? word.substr(0, word.length() - 1) : word;
    if (hasTrailingHalantMarker) {
        std::string v_forced_halant = transliterateDevanagari(cleanWord, 0, false, false, false, false, true);
        std::string v_no_halant = transliterateDevanagari(cleanWord, 0, false, false, false, false, false);
        addCandidate(v_forced_halant);
        addCandidate(v_no_halant);
        return candidates;
    }

    // Handle Urdu Script Separately
    if (lang == "ur" || lang.find("ur-") == 0) {
        addCandidate(transliterateUrdu(word));
        addCandidate(transliterateUrdu(lowerWord));
        if (maxCandidates > 0 && static_cast<int>(candidates.size()) > maxCandidates) {
            candidates.resize(maxCandidates);
        }
        return candidates;
    }

    // Pure Multi-Candidate Barahkhadi Rule Variations
    bool endsWithAh = (lowerWord.length() > 2 && (lowerWord.substr(lowerWord.length() - 2) == "ah" || lowerWord.substr(lowerWord.length() - 2) == "aH"));
    std::string v_visarga;
    if (endsWithAh) {
        std::string visargaWord = word.substr(0, word.length() - 2) + "aH";
        v_visarga = transliterateDevanagari(visargaWord, 0, false, false, false, false, false);
        addCandidate(v_visarga);
    }

    bool endsWithAm = (lowerWord.length() > 2 && lowerWord.substr(lowerWord.length() - 2) == "am");
    std::string v_anusvara_am;
    std::string v_halant_am;
    if (endsWithAm) {
        std::string anusvaraWord = word.substr(0, word.length() - 2) + "aM";
        v_anusvara_am = transliterateDevanagari(anusvaraWord, 0, false, false, false, false, false);
        v_halant_am = transliterateDevanagari(word, 0, false, false, false, false, true);
        addCandidate(v_anusvara_am);
        addCandidate(v_halant_am);
    }

    bool endsWithSingleA = (word.length() > 2 &&
                            (word.back() == 'a' || word.back() == 'A') &&
                            word[word.length() - 2] != 'a' &&
                            word[word.length() - 2] != 'A');

    int vowelsBeforeEnd = 0;
    for (size_t k = 0; k + 1 < word.length(); ++k) {
        char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(word[k])));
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

    char lastChar = static_cast<char>(std::tolower(static_cast<unsigned char>(cleanWord.back())));
    bool endsInConsonant = (lastChar != 'a' && lastChar != 'e' && lastChar != 'i' && lastChar != 'o' && lastChar != 'u');
    std::string v_halant;
    if (endsInConsonant) {
        v_halant = transliterateDevanagari(cleanWord, 0, false, false, false, false, true);
    }

    // Candidate variations generated purely algorithmically
    std::string v_std = transliterateDevanagari(word, 0, true, true, false, false);
    std::string v_schwa_aa = transliterateDevanagari(word, 0, true, true, false, true);
    std::string v_final_del = transliterateDevanagari(word, 0, false, true, false, false);
    std::string v_final_del_long = transliterateDevanagari(word, 0, false, true, true, false);
    std::string v_schwa_del = transliterateDevanagari(word, 0, false, true, false, true);
    std::string v_retro = transliterateDevanagari(lowerWord, 1, true, true, false, false);
    std::string v_nukta = transliterateDevanagari(lowerWord, 2, true, true, false, false);
    std::string v_first_long = transliterateDevanagari(lowerWord, 0, true, false, true, false);
    std::string v_short = transliterateDevanagari(lowerWord, 0, false, false, false, false);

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

    if (endsWithSingleA) {
        if (hasIntervocalicD) {
            // Hindi words with intervocalic flapped 'd' ending in -a (thoda -> थोड़ा, bada -> बड़ा)
            addCandidate(v_nukta);
            addCandidate(v_std);
            addCandidate(v_retro);
            addCandidate(v_schwa_aa);
            addCandidate(v_final_del);
        } else if (vowelsBeforeEnd > 0) {
            // Sanskrit/Hindi loanwords ending with schwa 'a' (yoga, karma, shiva, ashoka, rama, dharma, kulsrehstha, shreshtha)
            addCandidate(v_final_del);
            if (lowerWord.length() <= 5 && (lowerWord[1] == 'a' || lowerWord[0] == 'a')) {
                addCandidate(v_final_del_long);
            }
            addCandidate(v_std);
            addCandidate(v_schwa_aa);
            addCandidate(v_retro);
            addCandidate(v_nukta);
            addCandidate(v_first_long);
        } else {
            // Hinglish vowel-omitted words ending in 'a' (rha -> रहा, lga -> लगा, pta -> पता, gya -> गया)
            addCandidate(v_schwa_aa);
            addCandidate(v_schwa_del);
            addCandidate(v_std);
            addCandidate(v_final_del);
            addCandidate(v_retro);
            addCandidate(v_nukta);
        }
    } else {
        if (hasIntervocalicD) {
            // Hindi words with intervocalic flapped 'd' not ending in -a (thodi -> थोड़ी, thode -> थोड़े, gadi -> गाड़ी)
            addCandidate(v_nukta);
            addCandidate(v_std);
            addCandidate(v_retro);
            addCandidate(v_schwa_aa);
            if (!v_halant.empty()) addCandidate(v_halant);
        } else if (startsWithSanskritCluster) {
            // True Sanskrit clusters: priya -> प्रिया, prem -> प्रेम, swagat -> स्वागत, dhyan -> ध्यान
            addCandidate(v_std);
            addCandidate(v_schwa_aa);
            if (!v_halant.empty()) addCandidate(v_halant);
            addCandidate(v_retro);
            addCandidate(v_nukta);
            addCandidate(v_first_long);
        } else {
            // Hinglish contractions & standard words
            addCandidate(v_schwa_aa);
            addCandidate(v_schwa_del);
            addCandidate(v_std);
            if (!v_halant.empty()) addCandidate(v_halant);
            addCandidate(v_retro);
            addCandidate(v_nukta);
            addCandidate(v_first_long);
            addCandidate(v_short);
        }
    }

    if (maxCandidates > 0 && static_cast<int>(candidates.size()) > maxCandidates) {
        candidates.resize(maxCandidates);
    }

    return candidates;
}

} // namespace akshar
