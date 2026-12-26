#include "PlaybackLogic.h"

namespace kvikplay {

QByteArray buildAudioFilterChain(bool dialogueBoost, bool nightMode) {
    QByteArray chain;
    if (nightMode) chain += kNightModeFilter;
    if (dialogueBoost) {
        if (!chain.isEmpty()) chain += ',';
        chain += kDialogueBoostFilter;
    }
    return chain;
}

bool shouldAdvanceAtEnd(EndOfFileAction action, bool looping) {
    return action == EndOfFileAction::Next && !looping;
}

bool shouldStartReadAhead(double position, double duration, bool alreadyStarted,
                          EndOfFileAction action, bool looping) {
    if (alreadyStarted || !shouldAdvanceAtEnd(action, looping) || duration <= 0.0) return false;
    return duration - position < kReadAheadLeadSeconds;
}

} // namespace kvikplay
