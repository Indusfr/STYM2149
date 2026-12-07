// STYM2149 — plugin: the media keys of the keyboard, heard without the focus (the Player view)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// (The quoted request, in English: "Multimedia keys (play/pause, next, previous), even without the focus".)
// Play/Pause, Stop, Next and Previous of the keyboard taken for the application while it lives, whichever window has
// the focus (Indus, 16/11/2026 22:59: « Touches multimédia (lecture/pause, suivant, précédent), même sans focus »):
// on Windows, hot keys of a message-only window; elsewhere none (the window's own keys still come with the focus).
#pragma once
#include <functional>
#include <memory>

namespace stym {

// Owned by the editor (StymEditor) for the Player application; destroying it releases the keys. Created and destroyed
// on the message thread.
class GlobalMediaKeys {
public:
    virtual ~GlobalMediaKeys() = default;
    // `onKey` gets gemui::KeyEvent::kMediaPlay to kMediaPrevious on the message thread. Null: not here, or none of the
    // keys could be taken (another application holds them).
    static std::unique_ptr<GlobalMediaKeys> start(std::function<void(int)> onKey);
};

}  // namespace stym
