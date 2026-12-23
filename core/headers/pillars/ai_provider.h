/**
 * Pillar 5 interface for future on-device neural transliteration models
 * (e.g., IndicXlit quantized ONNX or full checkpoint; see Phase 4 of future_plan.md).
 * Currently probes model files on disk so UI readiness can report model presence.
 */
#ifndef CORE_PROVIDERS_AI_PROVIDER_H
#define CORE_PROVIDERS_AI_PROVIDER_H

#include "../../include/akshar.h"
#include "../languages.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace akshar {

class IAiProvider {
public:
    virtual ~IAiProvider() = default;
    virtual std::vector<std::string> infer(const std::string &word,
                                           int maxCandidates,
                                           const std::atomic<bool> *cancelFlag) const = 0;
    virtual AksharPillarInfo status() const = 0;
};

inline std::string probeAiModelPath(const std::string &langCode) {
    std::string code = stripLangSubtag(langCode);
    if (code.empty() ||
        code.find('/') != std::string::npos ||
        code.find('\\') != std::string::npos ||
        code.find("..") != std::string::npos) {
        return {};
    }

    namespace fs = std::filesystem;
    std::vector<fs::path> modelDirs;
    const char *xdgData = std::getenv("XDG_DATA_HOME");
    const char *home = std::getenv("HOME");
    if (xdgData && xdgData[0] != '\0') {
        modelDirs.emplace_back(fs::path(xdgData) / "akshar" / "models");
    }
    if (home && home[0] != '\0') {
        modelDirs.emplace_back(fs::path(home) / ".local" / "share" / "akshar" / "models");
    }
    modelDirs.emplace_back("/usr/local/share/akshar/models");
    modelDirs.emplace_back("/usr/share/akshar/models");

    const std::vector<std::string> filenames = {
        code + ".onnx",
        code + ".gguf",
        "multilingual.onnx",
        "multilingual.gguf",
    };

    for (const auto &dir : modelDirs) {
        for (const auto &name : filenames) {
            fs::path candidate = dir / name;
            std::error_code ec;
            if (fs::is_regular_file(candidate, ec) && !ec) {
                return candidate.string();
            }
        }
    }
    return {};
}

inline AksharPillarInfo getAiPillarStatus(const std::string &langCode, const IAiProvider *provider) {
    if (provider) {
        return provider->status();
    }
    if (!probeAiModelPath(langCode).empty()) {
        return AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Model file present (runtime pending)"};
    }
    return AksharPillarInfo{AKSHAR_PILLAR_MISSING, "Planned (no model installed)"};
}

} // namespace akshar

#endif // CORE_PROVIDERS_AI_PROVIDER_H
