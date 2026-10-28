#pragma once

// The chain behind SDL's ONE Windows message hook (text editor spec s5.5).
// SDL_SetWindowsMessageHook has a single process-wide slot (last writer wins);
// Window.cpp owns it for the session-end route and runs this chain from it, so
// every other consumer (the text editor's dead-key and layout hook) sees each
// message before TranslateMessage without replacing anyone.
//
// `msg` is a MSG* on Windows (opaque here so <windows.h> stays out of public
// headers). Return false to swallow the message. Hooks run on the thread that
// pumps SDL events, in registration order, and every hook sees every message
// (one swallowing does not hide it from the others). The chain calls hooks
// OUTSIDE its lock (finding 2.6): a hook may re-enter it (ImmAssociateContextEx
// sends messages; a nested pump runs the chain again) and may add or remove
// hooks -- a hook removed while a run is in flight is not called again by it.
// Portable C++ (R3-10): off Windows nothing runs the chain.

#include <Arcane/Modules/ArcaneWindowApi.hpp>

namespace Arcane
{
    using WindowsMessageHook = bool (*)(void* user, void* msg);

    ARC_WINDOW_API void AddWindowsMessageHook(WindowsMessageHook hook, void* user);      // a duplicate (hook, user) is ignored
    ARC_WINDOW_API void RemoveWindowsMessageHook(WindowsMessageHook hook, void* user);
    // Runs the chain; false when any hook swallowed. Window.cpp's SDL hook calls it.
    ARC_WINDOW_API bool RunWindowsMessageHooks(void* msg);
}
