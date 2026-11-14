// Text editor TE2-16 (spec s5.3, D14): every save outcome becomes the right
// banner with the right buttons, and each button saves by the right route; an
// unencodable character refuses the save; afterSave follows every success.
// Windows only: the save seams and file setups are Win32 (R3-10).
#if defined(_WIN32)
#include <catch2/catch_test_macros.hpp>
#include "Helpers/SettingsSweep.hpp"

#include <Arcane/Text/Core/TextCommands.hpp>
#include "TextEditor/Document/TextDocument.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

using namespace Arcane::Editor;
using A = TextBannerAction;

namespace
{
    struct ScratchDir
    {
        std::filesystem::path dir;
        explicit ScratchDir(const char* name) : dir(std::filesystem::temp_directory_path() / name)
        {
            Clear();
            std::filesystem::create_directories(dir);
        }
        ~ScratchDir() { Clear(); }
        void Clear()
        {
            std::error_code ec;
            if (std::filesystem::exists(dir, ec))
                for (const auto& e : std::filesystem::recursive_directory_iterator(dir, ec))
                    ::SetFileAttributesW(e.path().c_str(), FILE_ATTRIBUTE_NORMAL);
            std::filesystem::remove_all(dir, ec);
        }
    };

    void WriteAll(const std::filesystem::path& p, std::string_view bytes)
    {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    std::string Read(const std::filesystem::path& p) { return ReadFileShared(p, 1u << 20).bytes; }

    std::unique_ptr<TextDocument> OpenOrFail(const std::filesystem::path& p, TextDocumentServices s = {})
    {
        std::string error;
        std::unique_ptr<TextDocument> doc = TextDocument::Open(p, std::move(s), error);
        INFO(error);
        REQUIRE(doc != nullptr);
        return doc;
    }

    // Types `text` at `at` through TE1's command class, as the view would.
    void Type(TextDocument& doc, Arcane::Text::ByteOffset at, std::string_view text)
    {
        TextModel& model = doc.Model();
        Arcane::Text::TextCommands cmds(model.buffer, model.selections, DefaultEditContext(model));
        cmds.SetSelections({ Arcane::Text::Selection{ 0, at, at, std::nullopt } });
        cmds.InsertText(text);
    }

    std::uint32_t g_replaceError = 0;
    bool g_renameToBackup = false;
    std::uint32_t FakeReplace(const wchar_t* replaced, const wchar_t*, const wchar_t* backup)
    {
        if (g_renameToBackup) ::MoveFileExW(replaced, backup, 0);
        return g_replaceError;
    }
    std::uint32_t FakeMove(const wchar_t* from, const wchar_t* to, std::uint32_t flags)
    {
        return ::MoveFileExW(from, to, flags) ? 0u : ::GetLastError();
    }
    const SaveFileOps kFakeOps{ &FakeReplace, &FakeMove, nullptr };

    // Another program holds the file (the Restart Manager's answer, injected); the
    // replace itself is the real one.
    std::uint32_t RealReplace(const wchar_t* replaced, const wchar_t* replacement, const wchar_t* backup)
    {
        return ::ReplaceFileW(replaced, replacement, backup, 0, nullptr, nullptr) ? 0u : ::GetLastError();
    }
    std::vector<FileHolder> GameHoldsIt(const std::filesystem::path&) { return { FileHolder{ 4242u, "Game.exe", false } }; }
    const SaveFileOps kGameHolderOps{ &RealReplace, &FakeMove, &GameHoldsIt };
}

TEST_CASE("text save flow: a read-only file -- the VCS-worded banner, removal only behind a confirmation", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-readonly");
    const std::filesystem::path p = s.dir / "locked.txt";
    WriteAll(p, "checked in\n");
    REQUIRE(::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_READONLY));
    TextDocumentServices services;
    services.readOnlyReason = [](const std::filesystem::path&) { return std::string("locked by Git LFS -- run `git lfs lock`"); };
    auto doc = OpenOrFail(p, services);
    CHECK_FALSE(doc->ReadOnly());                          // the attribute refuses the SAVE, not the edit
    Type(*doc, 0, "x");

    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    CHECK(doc->Banner().kind == TextBannerKind::SaveReadOnly);
    CHECK(doc->Banner().message.find("locked by Git LFS") != std::string::npos);
    CHECK(BannerActions(doc->Banner()) == std::vector<A>{ A::SaveAs, A::RemoveReadOnlyAndSave, A::Cancel });
    CHECK(doc->Dirty());

    doc->ApplyBannerAction(A::RemoveReadOnlyAndSave);      // asks first, repeating the warning
    CHECK(doc->Banner().confirmingRemoveReadOnly);
    CHECK(doc->Banner().message.find("locked by Git LFS") != std::string::npos);
    CHECK(BannerActions(doc->Banner()) == std::vector<A>{ A::ConfirmRemoveReadOnly, A::Cancel });
    CHECK(Read(p) == "checked in\n");

    doc->ApplyBannerAction(A::ConfirmRemoveReadOnly);
    CHECK_FALSE(doc->Dirty());
    CHECK(doc->Banner().kind == TextBannerKind::None);
    CHECK(Read(p) == "xchecked in\n");
    CHECK((StatFile(p).attributes & FILE_ATTRIBUTE_READONLY) == 0);

    TextDocumentServices plain;
    const std::filesystem::path q = s.dir / "other.txt";
    WriteAll(q, "a\n");
    REQUIRE(::SetFileAttributesW(q.c_str(), FILE_ATTRIBUTE_READONLY));
    auto other = OpenOrFail(q, plain);
    Type(*other, 0, "b");
    CHECK_FALSE(other->Save());
    CHECK(other->Banner().message.find("may be under version control") != std::string::npos);   // no probe: the default wording
}

TEST_CASE("text save flow: another program holding the file -> the holders banner; Save anyway replaces", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-holders");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "old\n");
    TextDocumentServices services;
    services.saveOps = &kGameHolderOps;
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "new ");
    CHECK(doc->RequestSave() == SaveGestureResult::Deferred);
    CHECK(doc->Banner().kind == TextBannerKind::SaveHolders);
    CHECK(doc->Banner().message.find("Game.exe (pid 4242)") != std::string::npos);
    CHECK(BannerActions(doc->Banner()) == std::vector<A>{ A::OverwriteInPlace, A::SaveAnyway, A::Cancel });
    doc->ApplyBannerAction(A::SaveAnyway);
    CHECK_FALSE(doc->Dirty());
    CHECK(Read(p) == "new old\n");
}

TEST_CASE("text save flow: in use without delete sharing -> Retry / Save As / Overwrite in place", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-inuse");
    const std::filesystem::path p = s.dir / "data.csv";
    WriteAll(p, "old\n");
    auto doc = OpenOrFail(p);
    Type(*doc, 0, "new ");
    HANDLE h = ::CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(h != INVALID_HANDLE_VALUE);
    // This editor's own handle is no holder (finding 2.7): the save goes straight to
    // ReplaceFileW, which meets no delete sharing.
    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    CHECK(doc->Banner().kind == TextBannerKind::SaveInUse);
    CHECK(doc->Banner().message.find("in use by another program") != std::string::npos);
    CHECK(BannerActions(doc->Banner()) == std::vector<A>{ A::Retry, A::SaveAs, A::OverwriteInPlace, A::Cancel });
    CHECK(doc->Dirty());
    doc->ApplyBannerAction(A::OverwriteInPlace);
    ::CloseHandle(h);
    CHECK_FALSE(doc->Dirty());
    CHECK(Read(p) == "new old\n");
}

TEST_CASE("text save flow: partial ReplaceFileW failures keep the buffer dirty and say what happened", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-recovery");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "original\n");
    TextDocumentServices services;
    services.saveOps = &kFakeOps;
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "edited ");

    g_replaceError = ERROR_UNABLE_TO_MOVE_REPLACEMENT;
    g_renameToBackup = false;
    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    CHECK(doc->Banner().kind == TextBannerKind::SaveRecovery);
    CHECK(doc->Banner().message.find("unchanged") != std::string::npos);
    CHECK(doc->Dirty());
    CHECK(Read(p) == "original\n");

    g_replaceError = ERROR_UNABLE_TO_MOVE_REPLACEMENT_2;
    g_renameToBackup = true;
    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    CHECK(doc->Banner().message.find("put back") != std::string::npos);
    CHECK(Read(p) == "original\n");

    g_replaceError = ERROR_INVALID_FUNCTION;
    g_renameToBackup = false;
    CHECK(doc->RequestSave() == SaveGestureResult::Saved);
    CHECK(Read(p) == "edited original\n");
    CHECK(doc->Note().find("permissions") != std::string::npos);   // the ACL loss, said once
}

TEST_CASE("text save flow: Save As moves the identity; the original file is untouched", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-saveas");
    const std::filesystem::path p = s.dir / "a.md";
    WriteAll(p, "body\n");
    int identityChanges = 0;
    TextDocumentServices services;
    services.identityChanged = [&](TextDocument&) { ++identityChanges; };
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "new ");
    const std::filesystem::path target = s.dir / "b.md";
    CHECK(doc->SaveAs(target));
    CHECK(identityChanges == 1);
    CHECK(doc->Title() == "b.md");
    CHECK(doc->CanonicalPath() == *CanonicalFilePath(target));
    CHECK_FALSE(doc->Dirty());
    CHECK(Read(target) == "new body\n");
    CHECK(Read(p) == "body\n");
}

TEST_CASE("text save flow: trim and final newline are one undo step each; the fingerprint is recorded", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-transforms");
    const std::filesystem::path p = s.dir / "t.txt";
    WriteAll(p, "a  \nb\t");
    auto doc = OpenOrFail(p);
    const Arcane::Test::ScopedCodeLayer layer;
    const Arcane::Test::ScopedCodeRung trim("editor.text.trimTrailingWhitespace", Arcane::CVarValue::Bool(true));
    const Arcane::Test::ScopedCodeRung eol("editor.text.ensureFinalNewline", Arcane::CVarValue::Bool(true));
    CHECK(doc->Save());
    CHECK(Read(p) == "a\nb\n");
    CHECK(doc->Synced().selfSave.valid);
    CHECK(doc->Synced().selfSave.size == 4u);
    CHECK(doc->Synced().selfSave.mtime == StatFile(p).mtime);
    CHECK(doc->Synced().selfSave.hash == HashBytes("a\nb\n"));
    auto& sels = doc->Model().selections;
    CHECK(doc->Buffer().Undo(sels));
    CHECK(doc->Buffer().Text().ToString() == "a\nb");
    CHECK(doc->Buffer().Undo(sels));
    CHECK(doc->Buffer().Text().ToString() == "a  \nb\t");

    // Nothing to change: no transaction, so no empty undo step.
    TextModel& model = doc->Model();
    Arcane::Text::TextCommands cmds(model.buffer, model.selections, DefaultEditContext(model));
    CHECK(cmds.TrimTrailingWhitespace());
    CHECK(cmds.EnsureFinalNewline());
    CHECK(doc->Buffer().Text().ToString() == "a\nb\n");
    CHECK_FALSE(cmds.TrimTrailingWhitespace());
    CHECK_FALSE(cmds.EnsureFinalNewline());
    CHECK(cmds.Undo());
    CHECK(doc->Buffer().Text().ToString() == "a\nb");                 // the last step was EnsureFinalNewline's
}

// Rev-2 A10: Save and Save As notify before the save transforms edit the buffer
// (TE5a-22's vim adapter ends an open Insert transaction there); a refused save does not.
TEST_CASE("text save flow: the outside-change hook runs before the save transforms, never on a refused save", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-outside");
    const std::filesystem::path p = s.dir / "t.txt";
    WriteAll(p, "a  \n");
    auto doc = OpenOrFail(p);
    const Arcane::Test::ScopedCodeLayer layer;
    const Arcane::Test::ScopedCodeRung trim("editor.text.trimTrailingWhitespace", Arcane::CVarValue::Bool(true));
    int calls = 0;
    std::string seen;
    doc->SetOutsideChangeHook([&] { ++calls; seen = doc->Buffer().Text().ToString(); });
    CHECK(doc->Save());
    CHECK(calls == 1);
    CHECK(seen == "a  \n");                                  // before the trim edited the buffer
    CHECK(Read(p) == "a\n");
    CHECK(doc->SaveAs(s.dir / "u.txt"));
    CHECK(calls == 2);

    const std::filesystem::path bad = s.dir / "bad.txt";
    WriteAll(bad, "caf\xE9\n");                             // invalid UTF-8: read-only content
    auto ro = OpenOrFail(bad);
    int roCalls = 0;
    ro->SetOutsideChangeHook([&] { ++roCalls; });
    CHECK_FALSE(ro->Save());
    CHECK_FALSE(ro->SaveAs(s.dir / "v.txt"));
    CHECK(roCalls == 0);                                     // a refused save changes nothing
}

TEST_CASE("text save flow: a recent external write asks first; after recentWriteSeconds it saves", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-recent");
    const std::filesystem::path p = s.dir / "r.txt";
    WriteAll(p, "x\n");
    double clock = 100.0;
    TextDocumentServices services;
    services.now = [&] { return clock; };
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "y");
    doc->NoteExternalWrite();
    CHECK(doc->RequestSave() == SaveGestureResult::Deferred);
    CHECK(doc->Banner().message.find("written by another program") != std::string::npos);
    clock += 11.0;                                           // past editor.text.recentWriteSeconds (10)
    CHECK(doc->RequestSave() == SaveGestureResult::Saved);
}

TEST_CASE("text save flow: a character the encoding cannot hold refuses the save and names where it is", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-encode");
    const std::filesystem::path p = s.dir / "legacy.txt";
    const std::string original = "caf\xE9\r\n";              // a euro-free Windows-1252 file
    WriteAll(p, original);
    auto doc = OpenOrFail(p);
    doc->ApplyBannerAction(A::ReopenAs1252);
    REQUIRE(doc->Encoding() == Arcane::Text::TextEncoding::Windows1252);
    Type(*doc, 0, "\xE4\xB8\xAD");                            // U+4E2D: no Windows-1252 byte holds it

    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    CHECK(doc->Banner().kind == TextBannerKind::SaveEncodeError);
    CHECK(doc->Banner().message.find("Cannot save as Windows-1252") != std::string::npos);
    CHECK(doc->Banner().message.find("line 1, byte 1") != std::string::npos);
    CHECK(doc->Banner().message.find("U+4E2D") != std::string::npos);
    CHECK(BannerActions(doc->Banner()) == std::vector<A>{ A::SaveAsUtf8, A::SaveAs, A::Dismiss });
    CHECK(doc->Dirty());
    CHECK(Read(p) == original);                              // nothing was written
    CHECK_FALSE(doc->Save());
    CHECK(Read(p) == original);

    // Finding 2.12: a plain Save As keeps Windows-1252 and fails the same way...
    const std::filesystem::path copy = s.dir / "copy.txt";
    CHECK_FALSE(doc->SaveAs(copy));
    CHECK_FALSE(std::filesystem::exists(copy));
    CHECK(doc->Banner().kind == TextBannerKind::SaveEncodeError);
    doc->ApplyBannerAction(A::Dismiss);
    CHECK(doc->Banner().kind == TextBannerKind::None);
    CHECK(doc->Dirty());

    // ...so the banner offers Save as UTF-8: the same file, in an encoding that holds every character.
    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    doc->ApplyBannerAction(A::SaveAsUtf8);
    CHECK_FALSE(doc->Dirty());
    CHECK(doc->Banner().kind == TextBannerKind::None);
    CHECK(doc->Encoding() == Arcane::Text::TextEncoding::Utf8);
    CHECK(Read(p) == "\xE4\xB8\xAD" "caf\xC3\xA9\r\n");      // the line ending is kept
    CHECK(doc->Note().find("UTF-8") != std::string::npos);

    // SaveAs with an explicit encoding writes in it and makes it the document's.
    CHECK(doc->SaveAs(copy, Arcane::Text::TextEncoding::Utf16LE));
    CHECK(Read(copy) == std::string("\xFF\xFE\x2D\x4E" "c\0a\0f\0\xE9\0\r\0\n\0", 16));
    CHECK(doc->Encoding() == Arcane::Text::TextEncoding::Utf16LE);
}

TEST_CASE("text save flow: Save As onto a file another tab holds is refused before anything is written", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-saveas-open");
    const std::filesystem::path p = s.dir / "a.txt";
    const std::filesystem::path q = s.dir / "b.txt";
    WriteAll(p, "a\n");
    WriteAll(q, "b\n");
    std::filesystem::path asked;
    TextDocumentServices services;
    services.saveAsTargetOpenElsewhere = [&](TextDocument&, const std::filesystem::path& target)
    {
        asked = target;
        return target == *CanonicalFilePath(q);              // the other tab holds b.txt
    };
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "x");
    CHECK_FALSE(doc->SaveAs(q));
    CHECK(asked == *CanonicalFilePath(q));                   // asked with the canonical key
    CHECK(Read(q) == "b\n");                                 // the other tab's file is untouched
    CHECK(doc->CanonicalPath() == *CanonicalFilePath(p));    // and this document's identity too
    CHECK(doc->Dirty());
    CHECK(doc->Note().find("already open") != std::string::npos);
    CHECK(doc->SaveAs(s.dir / "c.txt"));                     // any other target still saves
    CHECK(Read(s.dir / "c.txt") == "xa\n");
}

TEST_CASE("text save flow: afterSave runs after every successful Save and Save As, never after a refused one", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-aftersave");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "one\n");
    int calls = 0;
    std::filesystem::path seen;
    TextDocumentServices services;
    services.afterSave = [&](TextDocument& d) { ++calls; seen = d.CanonicalPath(); };
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "x");
    CHECK(doc->Save());
    CHECK(calls == 1);
    CHECK(seen == *CanonicalFilePath(p));

    REQUIRE(::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_READONLY));
    Type(*doc, 0, "y");
    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    CHECK(doc->Banner().kind == TextBannerKind::SaveReadOnly);
    CHECK(calls == 1);                                       // a refused save is not a save

    const std::filesystem::path target = s.dir / "b.txt";
    CHECK(doc->SaveAs(target));
    CHECK(calls == 2);
    CHECK(seen == *CanonicalFilePath(target));              // called with the new identity in place
}
// TE2-15 carry (a): a UTF-16 file cut inside a surrogate pair keeps its raw held tail on
// every save of its OWN file -- here the overwrite-in-place banner route and the save
// transforms -- and the synced stamp stays short of the tail. Save As to another file
// does not carry it (TE2-17 fix round 1, I1).
TEST_CASE("text save flow: the held UTF-16 tail is written back by overwrite in place and after the transforms, never to a Save As copy", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-held");
    const std::filesystem::path p = s.dir / "held.log";
    const std::string stub("\x3D\xD8", 2);                                   // a lone high surrogate (LE)
    WriteAll(p, std::string("\xFF\xFE" "a\0", 4) + stub);
    auto doc = OpenOrFail(p);
    REQUIRE(doc->Encoding() == Arcane::Text::TextEncoding::Utf16LE);
    REQUIRE(doc->Buffer().Text().ToString() == "a");
    Type(*doc, 1, "b");

    // Overwrite in place (the in-use banner route).
    HANDLE h = ::CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(h != INVALID_HANDLE_VALUE);
    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    REQUIRE(doc->Banner().kind == TextBannerKind::SaveInUse);
    doc->ApplyBannerAction(A::OverwriteInPlace);
    ::CloseHandle(h);
    CHECK_FALSE(doc->Dirty());
    const std::string first = std::string("\xFF\xFE" "a\0" "b\0", 6) + stub;
    CHECK(Read(p) == first);
    CHECK(doc->Synced().stamp.size == first.size() - stub.size());
    CHECK(doc->Synced().selfSave.size == first.size());

    // A plain save with the final-newline transform on keeps it after the transformed body.
    const Arcane::Test::ScopedCodeLayer layer;
    const Arcane::Test::ScopedCodeRung eol("editor.text.ensureFinalNewline", Arcane::CVarValue::Bool(true));
    Type(*doc, 2, "c");
    CHECK(doc->Save());
    const std::string second = std::string("\xFF\xFE" "a\0" "b\0" "c\0" "\n\0", 10) + stub;
    CHECK(Read(p) == second);
    CHECK(doc->Synced().stamp.size == second.size() - stub.size());

    // TE2-17 fix round 1 (I1): the held tail belongs to the OWN file -- bytes a writer of
    // that file may still complete. Save As to another file never copies it, and the copy
    // then has nothing held.
    Type(*doc, 3, "d");
    const std::filesystem::path q = s.dir / "copy.log";
    CHECK(doc->SaveAs(q));
    const std::string third = std::string("\xFF\xFE" "a\0" "b\0" "c\0" "d\0" "\n\0", 12);
    CHECK(Read(q) == third);
    CHECK(Read(p) == second);
    CHECK(doc->Synced().stamp.size == third.size());
    Type(*doc, 4, "e");
    CHECK(doc->Save());
    CHECK(Read(q) == std::string("\xFF\xFE" "a\0" "b\0" "c\0" "d\0" "e\0" "\n\0", 14));
}

// Fix round 1 (I1): the buttons of a banner raised by a FAILED Save As save to THAT target.
TEST_CASE("text save flow: a failed Save As onto a read-only target -- Remove read-only acts on the target, never the original", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-saveas-ro");
    const std::filesystem::path p = s.dir / "orig.txt";
    const std::filesystem::path t = s.dir / "target.txt";
    WriteAll(p, "orig\n");
    WriteAll(t, "tgt\n");
    REQUIRE(::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_READONLY));
    REQUIRE(::SetFileAttributesW(t.c_str(), FILE_ATTRIBUTE_READONLY));
    auto doc = OpenOrFail(p);
    Type(*doc, 0, "x");
    CHECK_FALSE(doc->SaveAs(t));
    REQUIRE(doc->Banner().kind == TextBannerKind::SaveReadOnly);
    CHECK(doc->Banner().message.find("target.txt") != std::string::npos);

    doc->ApplyBannerAction(A::RemoveReadOnlyAndSave);
    REQUIRE(doc->Banner().confirmingRemoveReadOnly);
    CHECK(doc->Banner().message.find("target.txt") != std::string::npos);   // names the target, not orig.txt
    CHECK(doc->Banner().message.find("orig.txt") == std::string::npos);

    // Cancel clears the route: a later Retry would act on the original, so nothing is pending.
    doc->ApplyBannerAction(A::Cancel);
    CHECK(doc->Banner().kind == TextBannerKind::None);
    CHECK(Read(t) == "tgt\n");

    CHECK_FALSE(doc->SaveAs(t));
    doc->ApplyBannerAction(A::RemoveReadOnlyAndSave);
    doc->ApplyBannerAction(A::ConfirmRemoveReadOnly);
    CHECK_FALSE(doc->Dirty());
    CHECK(Read(t) == "xorig\n");
    CHECK((StatFile(t).attributes & FILE_ATTRIBUTE_READONLY) == 0);
    CHECK(Read(p) == "orig\n");
    CHECK((StatFile(p).attributes & FILE_ATTRIBUTE_READONLY) != 0);
    CHECK(doc->CanonicalPath() == *CanonicalFilePath(t));                  // the identity moved
}

TEST_CASE("text save flow: Save as UTF-8 after a failed Save As targets the copy, not the original", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-saveas-utf8");
    const std::filesystem::path p = s.dir / "legacy.txt";
    const std::string original = "caf\xE9\r\n";
    WriteAll(p, original);
    auto doc = OpenOrFail(p);
    doc->ApplyBannerAction(A::ReopenAs1252);
    Type(*doc, 0, "\xE4\xB8\xAD");
    const std::filesystem::path copy = s.dir / "copy.txt";
    CHECK_FALSE(doc->SaveAs(copy));
    REQUIRE(doc->Banner().kind == TextBannerKind::SaveEncodeError);
    doc->ApplyBannerAction(A::SaveAsUtf8);
    CHECK_FALSE(doc->Dirty());
    CHECK(Read(copy) == "\xE4\xB8\xAD" "caf\xC3\xA9\r\n");
    CHECK(Read(p) == original);                                            // untouched
    CHECK(doc->CanonicalPath() == *CanonicalFilePath(copy));
    CHECK(doc->Encoding() == Arcane::Text::TextEncoding::Utf8);
}

TEST_CASE("text save flow: an encoding-changing save drops the held UTF-16 tail", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-held-drop");
    const std::filesystem::path p = s.dir / "held.log";
    const std::string stub("\x3D\xD8", 2);
    WriteAll(p, std::string("\xFF\xFE" "a\0", 4) + stub);
    auto doc = OpenOrFail(p);
    Type(*doc, 1, "b");
    const std::filesystem::path q = s.dir / "utf8.txt";
    CHECK(doc->SaveAs(q, Arcane::Text::TextEncoding::Utf8));
    CHECK(Read(q) == "ab");                                                // no stub bytes
    Type(*doc, 2, "c");
    CHECK(doc->Save());
    CHECK(Read(q) == "abc");                                               // and none on the next save
}

TEST_CASE("text save flow: the open-elsewhere refusal does not run the outside-change hook", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-outside-elsewhere");
    const std::filesystem::path p = s.dir / "a.txt";
    const std::filesystem::path q = s.dir / "b.txt";
    WriteAll(p, "a\n");
    WriteAll(q, "b\n");
    TextDocumentServices services;
    services.saveAsTargetOpenElsewhere = [](TextDocument&, const std::filesystem::path&) { return true; };
    auto doc = OpenOrFail(p, services);
    int calls = 0;
    doc->SetOutsideChangeHook([&] { ++calls; });
    CHECK_FALSE(doc->SaveAs(q));
    CHECK(calls == 0);
}

TEST_CASE("text save flow: a successful Save As forgets the old file's recent write", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-saveas-reset");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "a\n");
    double clock = 100.0;
    TextDocumentServices services;
    services.now = [&] { return clock; };
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "x");
    doc->NoteExternalWrite();
    CHECK(doc->SaveAs(s.dir / "b.txt"));
    Type(*doc, 0, "y");
    CHECK(doc->RequestSave() == SaveGestureResult::Saved);                 // not Deferred by a's write
}

TEST_CASE("text save flow: an ACL denial offers Save As / Cancel only; the no-ACL note is said once", "[text-doc]")
{
    const ScratchDir s("arcane-te2-flow-acl");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "a\n");
    TextDocumentServices services;
    services.saveOps = &kFakeOps;
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "x");

    g_replaceError = ERROR_ACCESS_DENIED;
    g_renameToBackup = false;
    CHECK(doc->RequestSave() == SaveGestureResult::Refused);
    CHECK(doc->Banner().kind == TextBannerKind::SaveAccessDenied);
    CHECK(BannerActions(doc->Banner()) == std::vector<A>{ A::SaveAs, A::Cancel });
    CHECK(doc->Dirty());
    doc->ApplyBannerAction(A::Cancel);
    CHECK(doc->Banner().kind == TextBannerKind::None);

    g_replaceError = ERROR_INVALID_FUNCTION;
    CHECK(doc->Save());
    CHECK(doc->Note().find("permissions") != std::string::npos);
    doc->ShowNote("");
    Type(*doc, 0, "y");
    CHECK(doc->Save());
    CHECK(doc->Note().empty());                                            // said once
}
#endif   // _WIN32
