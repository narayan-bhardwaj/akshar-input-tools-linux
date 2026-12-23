#ifndef CORE_RULES_NE_RULES_H
#define CORE_RULES_NE_RULES_H

#include <string>
#include <vector>

namespace akshar::rules {

/**
 * Nepali ("ne") rules — native digit mapping (0-9).
 */
std::vector<std::string> transliterateNepali(const std::string &word, int maxCandidates = 5);

} // namespace akshar::rules

#endif // CORE_RULES_NE_RULES_H
