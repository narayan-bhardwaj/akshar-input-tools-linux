#ifndef CORE_RULES_TE_RULES_H
#define CORE_RULES_TE_RULES_H

#include <string>
#include <vector>

namespace akshar::rules {

/**
 * Telugu ("te") rules — native digit mapping (0-9).
 */
std::vector<std::string> transliterateTelugu(const std::string &word, int maxCandidates = 5);

} // namespace akshar::rules

#endif // CORE_RULES_TE_RULES_H
