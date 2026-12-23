#ifndef CORE_RULES_HI_RULES_H
#define CORE_RULES_HI_RULES_H

#include <string>
#include <vector>

namespace akshar::rules {

/**
 * Dedicated Hindi ("hi") syllable / Barahkhadi transliteration rules.
 * Preserves full Hindi + Hindustani/Urdu-loanword phonetic mappings
 * (nukta consonants q/z/f/kh/gh/d/dh, visarga, anusvara, chandrabindu, etc.).
 */
std::vector<std::string> transliterateHindi(const std::string &word,
                                            int maxCandidates = 5);

} // namespace akshar::rules

#endif // CORE_RULES_HI_RULES_H
