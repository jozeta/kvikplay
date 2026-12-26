#include "TestCheck.h"
#include <iostream>
#include "player/PlaybackLogic.h"

using namespace kvikplay;

int main() {
    std::cout << "[TestPlaybackLogic] Audio filter chain..." << std::endl;
    const QByteArray boost("dynaudnorm=f=75:g=25:p=0.55");
    const QByteArray night(kNightModeFilter);
    CHECK(buildAudioFilterChain(false, false).isEmpty());
    CHECK(buildAudioFilterChain(true, false) == boost);
    CHECK(buildAudioFilterChain(false, true) == night);
    CHECK(buildAudioFilterChain(true, true) == night + "," + boost);   // fixed order
    CHECK(night.startsWith("acompressor="));

    std::cout << "[TestPlaybackLogic] End of file..." << std::endl;
    CHECK(shouldAdvanceAtEnd(EndOfFileAction::Next, false));
    CHECK(!shouldAdvanceAtEnd(EndOfFileAction::Next, true));    // looping wins
    CHECK(!shouldAdvanceAtEnd(EndOfFileAction::Stop, false));
    CHECK(!shouldAdvanceAtEnd(EndOfFileAction::Stop, true));

    std::cout << "[TestPlaybackLogic] Read-ahead trigger..." << std::endl;
    const auto next = EndOfFileAction::Next;
    CHECK(!shouldStartReadAhead(100.0, 130.0, false, next, false));      // exactly 30 s left: not yet
    CHECK(shouldStartReadAhead(101.0, 130.0, false, next, false));
    CHECK(!shouldStartReadAhead(90.0, 130.0, false, next, false));
    CHECK(!shouldStartReadAhead(120.0, 130.0, true, next, false));       // once per file
    CHECK(!shouldStartReadAhead(120.0, 130.0, false, EndOfFileAction::Stop, false));
    CHECK(!shouldStartReadAhead(120.0, 130.0, false, next, true));       // looping
    CHECK(!shouldStartReadAhead(0.0, 0.0, false, next, false));          // duration unknown
    CHECK(shouldStartReadAhead(0.0, 20.0, false, next, false));          // short file: at once

    std::cout << "[TestPlaybackLogic] All tests passed!" << std::endl;
    return 0;
}
