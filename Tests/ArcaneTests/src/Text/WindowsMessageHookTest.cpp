// Text editor TE2-8 (spec s5.5): SDL's single Windows message hook is chained,
// not replaced -- every registered hook sees each message; any false swallows it.
// Windows only: the messages are MSGs (R3-10).
#if defined(_WIN32)
#include <catch2/catch_test_macros.hpp>

#include <Arcane/Platform/WindowsMessageHooks.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
    struct Counter
    {
        int  seen = 0;
        bool keep = true;
    };

    bool CountingHook(void* user, void* msg)
    {
        auto* c = static_cast<Counter*>(user);
        ++c->seen;
        CHECK(static_cast<const MSG*>(msg)->message == WM_NULL);
        return c->keep;
    }
}

TEST_CASE("windows message hooks: every hook sees each message, a false swallows it, removal stops it", "[text-input]")
{
    Counter a, b;
    Arcane::AddWindowsMessageHook(&CountingHook, &a);
    Arcane::AddWindowsMessageHook(&CountingHook, &b);
    Arcane::AddWindowsMessageHook(&CountingHook, &a);    // the same (hook, user) twice: registered once

    MSG m{};
    m.message = WM_NULL;
    CHECK(Arcane::RunWindowsMessageHooks(&m));
    CHECK(a.seen == 1);
    CHECK(b.seen == 1);

    b.keep = false;
    CHECK_FALSE(Arcane::RunWindowsMessageHooks(&m));   // swallowed...
    CHECK(a.seen == 2);                                 // ...after every hook saw it
    CHECK(b.seen == 2);

    Arcane::RemoveWindowsMessageHook(&CountingHook, &b);
    CHECK(Arcane::RunWindowsMessageHooks(&m));
    CHECK(a.seen == 3);
    CHECK(b.seen == 2);

    Arcane::RemoveWindowsMessageHook(&CountingHook, &a);
    CHECK(Arcane::RunWindowsMessageHooks(&m));
    CHECK(a.seen == 3);
    Arcane::AddWindowsMessageHook(nullptr, &a);         // a null hook is ignored
    CHECK(Arcane::RunWindowsMessageHooks(&m));
}

// Finding 2.6: a hook may re-enter the chain (ImmAssociateContextEx SENDS
// messages, a nested pump runs the chain again) and may add or remove hooks;
// the chain never calls a hook while holding its lock, and never calls a hook
// that was removed meanwhile.
namespace
{
    struct Reentrant
    {
        int  seen = 0;
        int  nested = 0;
        bool removeOther = false;
        void* other = nullptr;
    };

    bool OtherHook(void* user, void*)
    {
        ++static_cast<Reentrant*>(user)->seen;
        return true;
    }

    bool NestingHook(void* user, void* msg)
    {
        auto* r = static_cast<Reentrant*>(user);
        ++r->seen;
        if (static_cast<const MSG*>(msg)->message != WM_NULL)
            return true;
        MSG inner{};
        inner.message = WM_USER;
        CHECK(Arcane::RunWindowsMessageHooks(&inner));       // re-entered from inside a hook: no deadlock
        ++r->nested;
        if (r->removeOther)
            Arcane::RemoveWindowsMessageHook(&OtherHook, r->other);   // removed while the outer run is in flight
        return true;
    }
}

TEST_CASE("windows message hooks: a hook re-enters the chain and removes another hook without deadlock", "[text-input]")
{
    Reentrant outer, other;
    outer.removeOther = true;
    outer.other = &other;
    Arcane::AddWindowsMessageHook(&NestingHook, &outer);
    Arcane::AddWindowsMessageHook(&OtherHook, &other);
    MSG m{};
    m.message = WM_NULL;
    CHECK(Arcane::RunWindowsMessageHooks(&m));
    CHECK(outer.nested == 1);
    CHECK(outer.seen == 2);                                   // the outer message and the nested one
    CHECK(other.seen == 1);                                   // the nested run only: removed before the outer run reached it
    Arcane::RemoveWindowsMessageHook(&NestingHook, &outer);
    CHECK(Arcane::RunWindowsMessageHooks(&m));
    CHECK(other.seen == 1);
}
#endif   // _WIN32
