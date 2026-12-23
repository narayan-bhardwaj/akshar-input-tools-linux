#ifndef CORE_RULES_KN_RULES_H
#define CORE_RULES_KN_RULES_H

#include <string>
#include <vector>

namespace akshar::rules {

/**
 * Kannada ("kn") rules — native digit mapping (0-9).
 */
std::vector<std::string> transliterateKannada(const std::string &word, int maxCandidates = 5);

} // namespace akshar::rules

#endif // CORE_RULES_KN_RULES_H
