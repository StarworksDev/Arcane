#include <Arcane/Platform/WindowsMessageHooks.hpp>

#include <algorithm>
#include <mutex>
#include <vector>

namespace Arcane
{
    namespace
    {
        struct Entry
        {
            WindowsMessageHook hook;
            void*              user;
        };

        std::mutex& HooksMutex()
        {
            static std::mutex m;
            return m;
        }

        std::vector<Entry>& Hooks()
        {
            static std::vector<Entry> v;
            return v;
        }
    }

    void AddWindowsMessageHook(WindowsMessageHook hook, void* user)
    {
        if (!hook)
            return;
        const std::lock_guard lock(HooksMutex());
        std::vector<Entry>& v = Hooks();
        if (std::none_of(v.begin(), v.end(), [&](const Entry& e) { return e.hook == hook && e.user == user; }))
            v.push_back(Entry{ hook, user });
    }

    void RemoveWindowsMessageHook(WindowsMessageHook hook, void* user)
    {
        const std::lock_guard lock(HooksMutex());
        std::erase_if(Hooks(), [&](const Entry& e) { return e.hook == hook && e.user == user; });
    }

    bool RunWindowsMessageHooks(void* msg)
    {
        // Snapshot under the lock, call outside it (finding 2.6): a hook that
        // re-enters the chain or edits it can never deadlock on this mutex.
        std::vector<Entry> snapshot;
        {
            const std::lock_guard lock(HooksMutex());
            snapshot = Hooks();
        }
        bool keep = true;
        for (const Entry& e : snapshot)
        {
            bool registered = false;
            {
                const std::lock_guard lock(HooksMutex());   // removed meanwhile? then not called
                const std::vector<Entry>& v = Hooks();
                registered = std::any_of(v.begin(), v.end(), [&](const Entry& x) { return x.hook == e.hook && x.user == e.user; });
            }
            if (registered)
                keep = e.hook(e.user, msg) && keep;   // every hook sees every message
        }
        return keep;
    }
}
