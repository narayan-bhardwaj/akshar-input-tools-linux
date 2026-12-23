#ifndef CORE_RULES_MNI_RULES_H
#define CORE_RULES_MNI_RULES_H

#include <string>
#include <vector>

namespace akshar::rules {

/**
 * Manipuri ("mni") rules — native digit mapping (0-9).
 */
std::vector<std::string> transliterateManipuri(const std::string &word, int maxCandidates = 5);

} // namespace akshar::rules

#endif // CORE_RULES_MNI_RULES_H
