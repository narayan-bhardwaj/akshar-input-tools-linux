#ifndef _AKSHAR_STATE_H_
#define _AKSHAR_STATE_H_

#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputmethodentry.h>
#include <fcitx/event.h>
#include <fcitx/candidatelist.h>
#include <string>
#include <vector>
#include <cstdint>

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

class AksharState : public fcitx::InputContextProperty {
public:
    AksharState(AksharEngine *engine, fcitx::InputContext *ic);
    ~AksharState() override;

    void keyEvent(const fcitx::InputMethodEntry &entry, fcitx::KeyEvent &keyEvent);
    void reset();
    void updateUI();
    void setCandidates(const std::vector<std::string> &cacheCandidates,
                       const std::vector<std::string> &dictCandidates,
                       const std::vector<std::string> &ruleCandidates,
                       const std::vector<std::string> &googleCandidates = {});
    void commitSelected(const std::string &trailing = " ");
    void commitCandidate(size_t index, const std::string &trailing = " ");

    const std::string &buffer() const { return buffer_; }
    uint64_t requestSeq() const { return requestSeq_; }
    const std::string &currentLang() const { return currentLang_; }
    const std::vector<std::string> &cacheCandidates() const { return cacheCandidates_; }
    const std::vector<std::string> &dictCandidates() const { return dictCandidates_; }
    const std::vector<std::string> &ruleCandidates() const { return ruleCandidates_; }
    fcitx::InputContext *inputContext() const { return ic_; }

private:
    AksharEngine *engine_;
    fcitx::InputContext *ic_;
    std::string buffer_;
    std::string currentLang_;
    uint64_t requestSeq_;
    bool isEnabled_;
    std::vector<std::string> cacheCandidates_;
    std::vector<std::string> dictCandidates_;
    std::vector<std::string> ruleCandidates_;
    std::vector<std::string> currentCandidates_;
};

} // namespace akshar

#endif // _AKSHAR_STATE_H_
