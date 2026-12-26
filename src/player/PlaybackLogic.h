#pragma once

// Small, pure playback decisions, kept apart from mpv and the window so they can be unit
// tested: the audio filter chain, what the end of a video does, and when to read ahead.

#include <QByteArray>
#include "config/SettingsManager.h"

namespace kvikplay {

// Night mode: lowers loud peaks (explosions, music) so quiet speech can stay audible.
inline constexpr const char* kNightModeFilter =
    "acompressor=threshold=-24dB:ratio=4:attack=5:release=250:makeup=2";
// Dialogue boost: the dynamic audio normaliser lifts quiet passages.
inline constexpr const char* kDialogueBoostFilter = "dynaudnorm=f=75:g=25:p=0.55";

// mpv's whole "af" value for the enabled filters, always in the same order (night mode's
// compressor first, then the normaliser). Empty when none is on.
QByteArray buildAudioFilterChain(bool dialogueBoost, bool nightMode);

// Whether the end of a video starts the next file in the folder.
bool shouldAdvanceAtEnd(EndOfFileAction action, bool looping);

// How long before the end the next file is read ahead.
inline constexpr double kReadAheadLeadSeconds = 30.0;

// Whether to start reading ahead the next file now: once per file, only when the end
// plays the next file, and once less than kReadAheadLeadSeconds remain.
bool shouldStartReadAhead(double position, double duration, bool alreadyStarted,
                          EndOfFileAction action, bool looping);

} // namespace kvikplay
