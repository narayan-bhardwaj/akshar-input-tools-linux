/**
 * Per-InputContext state for the Fcitx 5 addon: active phonetic buffer, hot-reloaded
 * ime.conf preferences, debounced async Google API fetches, vertical word candidates,
 * and Option B horizontal post-space emoji mode.
 */
#ifndef _AKSHAR_STATE_H_
#define _AKSHAR_STATE_H_

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputmethodentry.h>
#include <fcitx/event.h>
#include <fcitx/candidatelist.h>
#include <fcitx-utils/event.h>

namespace akshar {

class AksharEngine;
class AksharState;

class AksharCandidateWord : public fcitx::CandidateWord {
public:
    AksharCandidateWord(AksharState *state, std::string text, std::string comment = "", std::string label = "");
    void select(fcitx::InputContext *inputContext) const override;
    const std::string &candidateText() const { return textStr_; }

private:
    AksharState *state_;
    std::string textStr_;
};

struct PillarPrefs {
    bool enableRecents = true;
    bool enableDict = true;
    bool enableRules = true;
    bool enableGoogle = true;
    bool enableIndicNumerals = true;
    bool enableEmoji = true;
};

struct ImeConfig {
    bool enableRecents = true;
    bool enableDict = true;
    bool enableRules = true;
    bool enableGoogle = true;
    bool enableIndicNumerals = true;
    bool enableEmoji = true;
    int maxSuggestionBoxSize = 10;
    int maxEmojiSuggestionSize = 6;
    std::unordered_map<std::string, PillarPrefs> perLang;

    PillarPrefs forLang(const std::string &langIdOrCode) const {
        PillarPrefs def{enableRecents, enableDict, enableRules, enableGoogle, enableIndicNumerals, enableEmoji};
        std::string code = langIdOrCode;
        size_t dash = code.find('-');
        if (dash != std::string::npos) {
            code = code.substr(0, dash);
        }
        for (char &ch : code) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        auto it = perLang.find(code);
        if (it != perLang.end()) {
            return it->second;
        }
        return def;
    }
};

class AksharState : public fcitx::InputContextProperty {
public:
    AksharState(AksharEngine *engine, fcitx::InputContext *ic);
    ~AksharState() override;

    void keyEvent(const fcitx::InputMethodEntry &entry, fcitx::KeyEvent &keyEvent);
    void reset();
    void updateUI();
    void setCandidates(const std::vector<std::string> &googleCandidates = {},
                       bool preserveCursor = false,
                       const std::string &lockedFirst = "");
    void commitSelected(const std::string &trailing = " ");
    void commitCandidate(size_t index, const std::string &trailing = " ");
    void commitTextAndLearn(const std::string &chosen, const std::string &trailing = " ");
    void showEmojiCandidates(const std::string &nativeWord, const std::string &romanWord);
    void clearEmojiCandidates();

    const std::string &buffer() const { return buffer_; }
    uint64_t requestSeq() const { return requestSeq_; }
    const std::string &currentLang() const { return currentLang_; }
    const std::vector<std::string> &currentCandidates() const { return currentCandidates_; }
    const ImeConfig &config() const { return config_; }
    fcitx::InputContext *inputContext() const { return ic_; }

private:
    void loadImeConfigIfChanged();
    void scheduleGoogleFetch(const std::string &queryWord, int fetchCount);

    AksharEngine *engine_;
    fcitx::InputContext *ic_;
    std::string buffer_;
    std::string currentLang_;
    uint64_t requestSeq_;
    bool isEnabled_;
    ImeConfig config_;
    std::string imeConfigPath_;
    long long imeConfigMtimeNs_;
    uint64_t imeConfigInode_ = 0;
    int64_t imeConfigSize_ = -1;
    std::unique_ptr<fcitx::EventSourceTime> googleDebounceTimer_;
    std::vector<std::string> currentCandidates_;
    bool emojiMode_ = false;
    std::vector<std::string> emojiCandidates_;
};

} // namespace akshar

#endif // _AKSHAR_STATE_H_
