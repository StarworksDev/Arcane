// Text editor TE2-17 (spec s3.5, s5.3, D-R10): external changes. Growth appends on
// the poll that sees it; a replacement acts once settled -- two agreeing polls,
// growth only past the pending end, or editor.text.follow.maxDebounceMs.
#include <catch2/catch_test_macros.hpp>
#include "Helpers/SettingsSweep.hpp"

#include <Arcane/Text/Core/FileCodec.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>
#include "TextEditor/Document/TextDocument.hpp"
#include "TextEditor/View/TextModel.hpp"

#if defined(_WIN32)   // R3-10: only the finding-2.15 race case needs it (the ReplaceFileW seam)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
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
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
            std::filesystem::create_directories(dir);
        }
        ~ScratchDir()
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    };

    void WriteAll(const std::filesystem::path& p, std::string_view bytes)
    {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    void AppendAll(const std::filesystem::path& p, std::string_view bytes)
    {
        std::ofstream(p, std::ios::binary | std::ios::app).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    std::string Read(const std::filesystem::path& p) { return ReadFileShared(p, 1u << 24).bytes; }

    std::unique_ptr<TextDocument> OpenOrFail(const std::filesystem::path& p, TextDocumentServices s = {})
    {
        std::string error;
        std::unique_ptr<TextDocument> doc = TextDocument::Open(p, std::move(s), error);
        INFO(error);
        REQUIRE(doc != nullptr);
        return doc;
    }

#if defined(_WIN32)
    // Finding 2.15: a writer appends right after our replace, before the save's own stat.
    std::uint32_t ReplaceThenWriterAppends(const wchar_t* replaced, const wchar_t* replacement, const wchar_t* backup)
    {
        if (!::ReplaceFileW(replaced, replacement, backup, 0, nullptr, nullptr))
            return ::GetLastError();
        AppendAll(std::filesystem::path(replaced), "writer line\n");
        return 0;
    }
    std::uint32_t RealMove(const wchar_t* from, const wchar_t* to, std::uint32_t flags)
    {
        return ::MoveFileExW(from, to, flags) ? 0u : ::GetLastError();
    }
    const SaveFileOps kWriterRaceOps{ &ReplaceThenWriterAppends, &RealMove, nullptr };
#endif   // _WIN32

    std::string TextOf(TextDocument& d) { return d.Buffer().Text().ToString(); }

    void Type(TextDocument& doc, Arcane::Text::ByteOffset at, std::string_view text)
    {
        TextModel& model = doc.Model();
        Arcane::Text::TextCommands cmds(model.buffer, model.selections, DefaultEditContext(model));
        cmds.SetSelections({ Arcane::Text::Selection{ 0, at, at, std::nullopt } });
        cmds.InsertText(text);
    }

    void Settle(TextDocument& d) { d.PollDisk(); d.PollDisk(); }   // a replacement acts on the second of two equal polls (D-R10's first rule)
}

TEST_CASE("external change: a rewrite waits one poll; a clean document reloads silently as one undoable step", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-clean");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "one\ntwo\n");
    auto doc = OpenOrFail(p);
    Type(*doc, 4, "X");
    REQUIRE(doc->Save());
    WriteAll(p, "one\nTWO\nthree\n");                      // grew, but the bytes before the old end changed: a rewrite
    doc->PollDisk();
    CHECK(TextOf(*doc) == "one\nXtwo\n");                  // a writer may be mid-way through replacing it: wait for a second equal poll
    doc->PollDisk();
    CHECK(TextOf(*doc) == "one\nTWO\nthree\n");
    CHECK_FALSE(doc->Dirty());
    CHECK(doc->Banner().kind == TextBannerKind::None);
    CHECK(doc->AppendCount() == 0u);
    auto& sels = doc->Model().selections;
    REQUIRE(doc->Buffer().Undo(sels));                     // Ctrl+Z after a reload restores the previous version...
    CHECK(TextOf(*doc) == "one\nXtwo\n");
    CHECK(doc->Dirty());                                   // ...which no longer equals the file on disk
    REQUIRE(doc->Buffer().Undo(sels));                     // and the history behind it stays valid
    CHECK(TextOf(*doc) == "one\ntwo\n");
}

TEST_CASE("external change: a dirty document gets Reload / Keep mine; Reload is one Ctrl+Z away from mine", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-dirty");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "base\n");
    auto doc = OpenOrFail(p);
    Type(*doc, 0, "mine ");
    WriteAll(p, "theirs\n");
    Settle(*doc);
    CHECK(doc->Banner().kind == TextBannerKind::ChangedOnDisk);
    CHECK(BannerActions(doc->Banner()) == std::vector<A>{ A::Reload, A::KeepMine });
    CHECK(TextOf(*doc) == "mine base\n");
    doc->ApplyBannerAction(A::Reload);
    CHECK(TextOf(*doc) == "theirs\n");
    CHECK_FALSE(doc->Dirty());
    REQUIRE(doc->Buffer().Undo(doc->Model().selections));
    CHECK(TextOf(*doc) == "mine base\n");                  // a mistaken Reload is one Ctrl+Z away
    CHECK(doc->Dirty());

    WriteAll(p, "theirs again\n");
    Settle(*doc);
    REQUIRE(doc->Banner().kind == TextBannerKind::ChangedOnDisk);
    doc->ApplyBannerAction(A::KeepMine);
    CHECK(doc->Banner().kind == TextBannerKind::None);
    CHECK(TextOf(*doc) == "mine base\n");
    doc->ApplyBannerAction(A::SaveAnyway);                 // no banner open: nothing happens
    CHECK(doc->Dirty());
}

TEST_CASE("external change: growth appends to a clean document on the poll that sees it -- no undo entry, still clean, history intact", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-append");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "line 1\n");
    auto doc = OpenOrFail(p);
    Type(*doc, 0, "> ");
    REQUIRE(doc->Save());
    const std::uint64_t changeId = doc->Buffer().ChangeId();
    AppendAll(p, "line 2\nline 3\n");
    doc->PollDisk();                                       // ONE poll: appends are never debounced
    CHECK(TextOf(*doc) == "> line 1\nline 2\nline 3\n");
    CHECK_FALSE(doc->Dirty());
    CHECK(doc->Buffer().ChangeId() == changeId);
    CHECK(doc->Synced().stamp.size == Read(p).size());
    CHECK(doc->AppendCount() == 1u);

    AppendAll(p, "line 4\n");                              // a second append lands on the first (the window hash moved on)
    doc->PollDisk();
    CHECK(TextOf(*doc) == "> line 1\nline 2\nline 3\nline 4\n");
    CHECK_FALSE(doc->Dirty());
    CHECK(doc->AppendCount() == 2u);
    doc->PollDisk();                                       // nothing new: no further append
    CHECK(doc->AppendCount() == 2u);

    REQUIRE(doc->Buffer().Undo(doc->Model().selections));  // the old edit undoes; the appended tail stays
    CHECK(TextOf(*doc) == "line 1\nline 2\nline 3\nline 4\n");
}

TEST_CASE("external change: a file that grows between every poll shows each poll's lines at once (Review Focus F1)", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-steady");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "start\n");
    auto doc = OpenOrFail(p);
    Type(*doc, 0, "# ");
    REQUIRE(doc->Save());
    const bool couldUndo = doc->Buffer().CanUndo();
    REQUIRE(couldUndo);
    std::string expected = "# start\n";
    for (int i = 1; i <= 10; ++i)
    {
        const std::string line = "tick " + std::to_string(i) + "\n";
        AppendAll(p, line);                                // the writer never pauses: the stamp differs at every poll
        expected += line;
        doc->PollDisk();
        INFO("poll " << i);
        CHECK(TextOf(*doc) == expected);                   // this poll's complete lines are already in the buffer
        CHECK_FALSE(doc->Dirty());
        CHECK(doc->Buffer().CanUndo() == couldUndo);       // an append is no undo entry
        CHECK(doc->AppendCount() == static_cast<std::uint64_t>(i));
    }
    REQUIRE(doc->Buffer().Undo(doc->Model().selections));  // the pre-growth edit is still the top of the history
    CHECK(TextOf(*doc) == expected.substr(2));
}

TEST_CASE("external change: a UTF-16LE file growing by odd byte counts appends exactly its complete lines (Review Focus F2)", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-utf16");
    const std::filesystem::path p = s.dir / "wide.log";
    WriteAll(p, std::string("\xFF\xFE" "a\0\n\0", 6));       // BOM + "a\n"
    auto doc = OpenOrFail(p);
    REQUIRE(doc->Encoding() == Arcane::Text::TextEncoding::Utf16LE);
    REQUIRE_FALSE(doc->ReadOnly());

    AppendAll(p, std::string("b\0\n\0c", 5));              // 5 bytes: "b\n" and the first half of 'c'
    doc->PollDisk();
    CHECK(TextOf(*doc) == "a\nb\n");                       // decoded as BOM-less UTF-16LE, no NULs; the half unit waits
    CHECK(doc->Synced().stamp.size == 10u);                // the synced size advanced by the 4 consumed bytes only
    CHECK_FALSE(doc->Dirty());
    CHECK_FALSE(doc->ReadOnly());
    CHECK(doc->AppendCount() == 1u);

    AppendAll(p, std::string("\0\n\0", 3));                // 3 more bytes complete 'c' and its break
    doc->PollDisk();
    CHECK(TextOf(*doc) == "a\nb\nc\n");
    CHECK(doc->Synced().stamp.size == 14u);
    CHECK(doc->AppendCount() == 2u);
    CHECK_FALSE(doc->Dirty());
    CHECK(doc->Encoding() == Arcane::Text::TextEncoding::Utf16LE);
}

// Rev-2 T1 (TE1-11 heldBytes): the stray byte of an odd UTF-16 body waits outside the
// synced state; the append that completes its unit brings it in -- and until then a
// poll sees nothing (no banner for a dirty document either).
TEST_CASE("external change: a held odd UTF-16 byte is completed by the next append (Review Focus F2)", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-utf16held");
    const std::filesystem::path p = s.dir / "odd.log";
    WriteAll(p, std::string("\xFF\xFE" "a\0\n\0b", 7));     // FF FE 61 00 0A 00 62
    auto doc = OpenOrFail(p);
    REQUIRE(TextOf(*doc) == "a\n");
    REQUIRE(doc->Synced().stamp.size == 6u);
    doc->PollDisk();                                       // only the held byte lies past the synced end
    CHECK(TextOf(*doc) == "a\n");
    CHECK(doc->AppendCount() == 0u);
    AppendAll(p, std::string(1, '\0'));                    // the other half of 'b'
    doc->PollDisk();
    CHECK(TextOf(*doc) == "a\nb");
    CHECK(doc->Encoding() == Arcane::Text::TextEncoding::Utf16LE);
    CHECK_FALSE(doc->ReadOnly());
    CHECK_FALSE(doc->Dirty());
    CHECK(doc->Synced().stamp.size == 8u);
    CHECK(doc->AppendCount() == 1u);

    WriteAll(p, std::string("\xFF\xFE" "a\0\n\0b", 7));
    auto dirty = OpenOrFail(p);
    Type(*dirty, 0, "x");
    dirty->PollDisk();
    CHECK(dirty->Banner().kind == TextBannerKind::None);   // a partial character is not a change on disk
}

// Rev-2 A10: an append and a reload notify before they change the buffer; a poll
// that finds nothing does not.
TEST_CASE("external change: the outside-change hook runs before an append and a reload, never on a quiet poll", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-outside");
    const std::filesystem::path p = s.dir / "a.log";
    WriteAll(p, "one\n");
    auto doc = OpenOrFail(p);
    int calls = 0;
    std::string seen;
    doc->SetOutsideChangeHook([&] { ++calls; seen = TextOf(*doc); });
    doc->PollDisk();
    CHECK(calls == 0);                                     // nothing changed: no notification
    AppendAll(p, "two\n");
    doc->PollDisk();
    CHECK(calls == 1);
    CHECK(seen == "one\n");                                // before AppendExternal
    CHECK(TextOf(*doc) == "one\ntwo\n");
    WriteAll(p, "new\n");
    Settle(*doc);
    CHECK(calls == 2);
    CHECK(seen == "one\ntwo\n");                           // before ReloadExternal
    CHECK(TextOf(*doc) == "new\n");
}

TEST_CASE("external change: a dirty document whose file grows gets the banner, not an append", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-dirtygrow");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "line 1\n");
    auto doc = OpenOrFail(p);
    Type(*doc, 0, "mine ");
    AppendAll(p, "line 2\n");
    doc->PollDisk();                                       // growth is decided on the poll that sees it
    CHECK(doc->Banner().kind == TextBannerKind::ChangedOnDisk);
    CHECK(TextOf(*doc) == "mine line 1\n");
    CHECK(doc->AppendCount() == 0u);
}

TEST_CASE("external change: truncation and rotation reload; a deleted file shows the banner and Save recreates it", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-rotate");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "aaaa\nbbbb\n");
    auto doc = OpenOrFail(p);
    WriteAll(p, "a\n");                                    // truncated
    doc->PollDisk();
    CHECK(TextOf(*doc) == "aaaa\nbbbb\n");                 // a truncation waits for a second equal poll
    doc->PollDisk();
    CHECK(TextOf(*doc) == "a\n");
    WriteAll(p, "zzzzzzzz\nnew log\n");                    // grew, but the bytes before the old end changed: rotation
    Settle(*doc);
    CHECK(TextOf(*doc) == "zzzzzzzz\nnew log\n");
    CHECK_FALSE(doc->Dirty());

    std::filesystem::remove(p);
    Settle(*doc);
    CHECK(doc->Banner().kind == TextBannerKind::DeletedOnDisk);
    CHECK(BannerActions(doc->Banner()) == std::vector<A>{ A::Dismiss });
    Type(*doc, 0, "!");
    CHECK(doc->Save());
    CHECK(Read(p) == "!zzzzzzzz\nnew log\n");
}

TEST_CASE("external change: the document's own save is invisible to the poll", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-selfsave");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "x\n");
    auto doc = OpenOrFail(p);
    Type(*doc, 0, "y");
    REQUIRE(doc->Save());
    const std::uint64_t changeId = doc->Buffer().ChangeId();
    Settle(*doc);
    Settle(*doc);
    CHECK(doc->Banner().kind == TextBannerKind::None);
    CHECK(doc->Buffer().ChangeId() == changeId);
    CHECK(TextOf(*doc) == "yx\n");
}

TEST_CASE("external change: a tail that completes a lone CR reloads; a read-only document appends", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-crlf");
    const std::filesystem::path p = s.dir / "mac.txt";
    WriteAll(p, "a\r");
    auto doc = OpenOrFail(p);
    AppendAll(p, "\nb");
    doc->PollDisk();                                       // appended growth: decided on this poll
    CHECK(TextOf(*doc) == "a\nb");                         // reloaded, not "a\n\nb"
    CHECK_FALSE(doc->Dirty());

    const std::filesystem::path bin = s.dir / "dump.log";
    WriteAll(bin, std::string("ok\0", 3));
    auto ro = OpenOrFail(bin);
    REQUIRE(ro->ReadOnly());
    AppendAll(bin, "more\n");
    ro->PollDisk();
    CHECK(TextOf(*ro) == std::string("ok\0more\n", 8));
    CHECK(ro->AppendCount() == 1u);
}

TEST_CASE("external change: a tail that is not valid text in the document's encoding turns it read-only instead of appending editable text", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-badtail");

    const std::filesystem::path u8 = s.dir / "game.log";
    WriteAll(u8, "line 1\n");
    auto a = OpenOrFail(u8);
    REQUIRE_FALSE(a->ReadOnly());
    AppendAll(u8, "bad \xFF\n");                         // an invalid UTF-8 byte in the tail
    a->PollDisk();
    CHECK(TextOf(*a) == "line 1\nbad \xFF\n");             // kept exactly: the buffer equals the file...
    CHECK(a->ReadOnly());                                   // ...but it is not editable text
    CHECK(a->ReadOnlyReason() == TextReadOnlyReason::InvalidUtf8);
    CHECK(a->Banner().kind == TextBannerKind::ReadOnlyContent);
    CHECK_FALSE(a->Dirty());
    CHECK(a->AppendCount() == 1u);
    AppendAll(u8, "line 3\n");                             // later valid growth still appends; the reason stays
    a->PollDisk();
    CHECK(a->AppendCount() == 2u);
    CHECK(a->ReadOnlyReason() == TextReadOnlyReason::InvalidUtf8);

    const std::filesystem::path nul = s.dir / "dump.txt";
    WriteAll(nul, "ok\n");
    auto b = OpenOrFail(nul);
    AppendAll(nul, std::string("x\0y\n", 4));            // a NUL in a UTF-8 tail: Binary (TE1-11)
    b->PollDisk();
    CHECK(TextOf(*b) == std::string("ok\nx\0y\n", 7));
    CHECK(b->ReadOnlyReason() == TextReadOnlyReason::Binary);

    const std::filesystem::path wide = s.dir / "wide.log";
    WriteAll(wide, std::string("\xFF\xFE" "a\0\n\0", 6));     // BOM + "a\n"
    auto c = OpenOrFail(wide);
    REQUIRE_FALSE(c->ReadOnly());
    AppendAll(wide, std::string("\x00\xDC" "b\0\n\0", 6));  // a lone LOW surrogate, then "b\n"
    c->PollDisk();
    CHECK(c->ReadOnly());
    CHECK(c->ReadOnlyReason() == TextReadOnlyReason::InvalidUtf16);
    CHECK(c->Encoding() == Arcane::Text::TextEncoding::Utf16LE);
    CHECK(c->AppendCount() == 1u);
    CHECK_FALSE(c->Dirty());
}

TEST_CASE("external change: Tick polls on editor.text.watchPollSeconds", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-tick");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "1\n");
    auto doc = OpenOrFail(p);
    WriteAll(p, "22\n");                                   // a new SIZE: the stamp sees it even within one mtime tick (finding 2.11)
    doc->Tick(0.5);
    doc->Tick(0.4);                                        // 0.9 s: not yet a poll
    CHECK(TextOf(*doc) == "1\n");
    doc->Tick(0.2);                                        // poll 1: a rewrite, seen once
    doc->Tick(1.0);                                        // poll 2: the same stamp -- settled
    CHECK(TextOf(*doc) == "22\n");
}

// Review Focus F1 (b), D-R10: a game truncates its log at start, then writes before
// every poll. No two consecutive polls ever see the same stamp, so the old
// "two equal stamps" rule never fired; growth past the truncated end settles it.
TEST_CASE("external change: a log truncated and then written before every poll reloads on the next poll and keeps appending", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-truncgrow");
    const std::filesystem::path p = s.dir / "game.log";
    std::string old;
    for (int i = 0; i < 200; ++i)
        old += "previous session line " + std::to_string(i) + "\n";
    WriteAll(p, old);
    double clock = 0.0;
    TextDocumentServices services;
    services.now = [&] { return clock; };
    auto doc = OpenOrFail(p, services);

    WriteAll(p, "session start\n");                       // truncated...
    FileStamp prev = StatFile(p);
    doc->PollDisk();                                       // a replacement, seen once
    CHECK(TextOf(*doc) == old);
    std::string expected = "session start\n";
    for (int i = 1; i <= 6; ++i)
    {
        const std::string line = "frame " + std::to_string(i) + "\n";
        AppendAll(p, line);                                // ...then written before every poll
        expected += line;
        const FileStamp now = StatFile(p);
        CHECK_FALSE(SameStamp(prev, now));                 // the stamp never repeats
        prev = now;
        clock += 0.25;
        doc->PollDisk();
        INFO("poll " << i);
        CHECK(TextOf(*doc) == expected);                   // poll 1 reloads (growth only past the pending end); later polls append
        CHECK_FALSE(doc->Dirty());
    }
    CHECK(doc->AppendCount() == 5u);
}

// D-R10's cap: a file rewritten in place at every poll (not growth) loads as it is
// once editor.text.follow.maxDebounceMs has passed since the first sighting.
TEST_CASE("external change: a file that never stops being rewritten loads after editor.text.follow.maxDebounceMs", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-cap");
    const std::filesystem::path p = s.dir / "status.txt";
    WriteAll(p, "original\n");
    double clock = 0.0;
    TextDocumentServices services;
    services.now = [&] { return clock; };
    auto doc = OpenOrFail(p, services);
    Arcane::Test::SkipIfCompiledOut("editor.text.follow.maxDebounceMs");   // R3-11: Dev, compiled out of Dist
    const Arcane::Test::ScopedCodeRung cap("editor.text.follow.maxDebounceMs", Arcane::CVarValue::UInt32(1000u));
    const char* const versions[] = { "AAAA\n", "BBBBBB\n", "CCCC\n", "DDDDDD\n", "EEEE\n" };
    for (const char* v : versions)                         // a different size each poll, the bytes before the end changed
    {
        WriteAll(p, v);
        doc->PollDisk();
        INFO("poll at " << clock << " s");
        if (clock < 1.0)
            CHECK(TextOf(*doc) == "original\n");           // still settling
        else
            CHECK(TextOf(*doc) == v);                      // the cap passed: loaded as it is now
        clock += 0.25;
    }
}

// Review Focus F1 (c), findings 2.8/2.9: under the dirty banner the synced state
// stays what the clean buffer equals, so growth is still an append; Undo back to
// clean takes it in, and Ctrl+S never writes the old text over the writer's lines.
TEST_CASE("external change: growth under the dirty banner stays an append; back to clean, a save keeps the writer's lines", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-dirtyundo");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "line 1\n");
    auto doc = OpenOrFail(p);
    Type(*doc, 0, "mine ");
    AppendAll(p, "line 2\n");
    doc->PollDisk();
    REQUIRE(doc->Banner().kind == TextBannerKind::ChangedOnDisk);
    CHECK(doc->Synced().stamp.size == 7u);                 // m_synced still describes "line 1\n"
    AppendAll(p, "line 3\n");
    doc->PollDisk();                                       // more growth: still the banner, never a silent drop
    CHECK(doc->Banner().kind == TextBannerKind::ChangedOnDisk);
    CHECK(TextOf(*doc) == "mine line 1\n");

    REQUIRE(doc->Buffer().Undo(doc->Model().selections));  // back to clean, before any further poll
    REQUIRE_FALSE(doc->Dirty());
    CHECK(doc->RequestSave() == SaveGestureResult::Deferred);   // the writer is active, so the save asks first...
    CHECK(TextOf(*doc) == "line 1\nline 2\nline 3\n");    // ...and the clean buffer took the writer's lines in, as an append
    CHECK(doc->AppendCount() == 1u);
    CHECK(Read(p) == "line 1\nline 2\nline 3\n");
    doc->ApplyBannerAction(A::SaveAnyway);
    CHECK(Read(p) == "line 1\nline 2\nline 3\n");          // nothing the writer wrote was lost
    CHECK_FALSE(doc->Dirty());
}

// Finding 2.13 (F3 on the reload path) and 2.14 (the reload goes through AdoptDecoded).
TEST_CASE("external change: a reload that ends read-only content or changes the encoding clears undo; the read-only banner goes with it", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-reloadro");
    const std::filesystem::path p = s.dir / "legacy.txt";
    WriteAll(p, "caf\xE9\n");                              // invalid UTF-8: read-only, raw bytes
    auto doc = OpenOrFail(p);
    REQUIRE(doc->ReadOnly());
    REQUIRE(doc->Banner().kind == TextBannerKind::ReadOnlyContent);
    WriteAll(p, "cafe!\n");                                // a writer fixes it on disk
    Settle(*doc);
    CHECK(TextOf(*doc) == "cafe!\n");
    CHECK_FALSE(doc->ReadOnly());
    CHECK(doc->Banner().kind == TextBannerKind::None);     // AdoptDecoded: no stale read-only banner
    CHECK_FALSE(doc->Buffer().CanUndo());                  // Ctrl+Z can never bring the invalid bytes back as editable text
    CHECK(doc->Note().find("Undo history was cleared") != std::string::npos);

    const std::filesystem::path q = s.dir / "wide.txt";
    WriteAll(q, "a\n");
    auto other = OpenOrFail(q);
    Type(*other, 0, "x");
    REQUIRE(other->Save());                                // an undoable edit in its history
    WriteAll(q, std::string("\xFF\xFE" "b\0\n\0", 6));     // the file comes back as UTF-16LE
    Settle(*other);
    CHECK(other->Encoding() == Arcane::Text::TextEncoding::Utf16LE);
    CHECK(TextOf(*other) == "b\n");
    CHECK_FALSE(other->Buffer().CanUndo());                // undo would put UTF-8-decoded text under the UTF-16 label
}

// Finding 2.15: the synced stamp is what the save WROTE, so an append that lands
// between the replace and any later stat is shown, never absorbed.
#if defined(_WIN32)   // R3-10: the race is injected through the Win32 save seam
TEST_CASE("external change: an append right after our own save is shown on the next poll", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-saverace");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "x\n");
    TextDocumentServices services;
    services.saveOps = &kWriterRaceOps;
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "y");
    REQUIRE(doc->Save());
    CHECK(Read(p) == "yx\nwriter line\n");
    CHECK(doc->Synced().stamp.size == 3u);                 // "yx\n": what we wrote, not the file's 15 bytes
    CHECK(doc->Synced().stamp.size == doc->Synced().selfSave.size);
    doc->PollDisk();                                       // growth past our end: an append, at once
    CHECK(TextOf(*doc) == "yx\nwriter line\n");
    CHECK_FALSE(doc->Dirty());
    CHECK(doc->AppendCount() == 1u);
}
#endif   // _WIN32

TEST_CASE("external change: reloading more than editor.text.undoMemoryMB clears the history and says so", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-bigreload");
    const std::filesystem::path p = s.dir / "big.log";
    WriteAll(p, std::string(2u * 1024u * 1024u, 'a'));
    auto doc = OpenOrFail(p);
    Arcane::Test::SkipIfCompiledOut("editor.text.undoMemoryMB");   // R3-11: Dev, compiled out of Dist
    const Arcane::Test::ScopedCodeRung limit("editor.text.undoMemoryMB", Arcane::CVarValue::UInt32(1u));
    WriteAll(p, "small\n");
    Settle(*doc);
    CHECK(TextOf(*doc) == "small\n");
    CHECK(doc->Note().find("History cleared") != std::string::npos);   // from LastReloadClearedHistory(), through ShowNote
    CHECK_FALSE(doc->Buffer().CanUndo());
    CHECK_FALSE(doc->Buffer().Undo(doc->Model().selections));
    CHECK_FALSE(doc->Dirty());
}

// Controller carry (b): an append that completes the held UTF-16 stub takes those
// bytes into the text, so they are no longer held -- the next save writes every byte
// once, and the synced state stays the file's. A partial character that arrives later
// is held in its turn: a save writes it back, and the append that completes it lands.
TEST_CASE("external change: an append that completes a held surrogate stub is saved once, never twice", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-heldsave");
    const std::filesystem::path p = s.dir / "emoji.log";
    const std::string bom("\xFF\xFE", 2);
    const std::string a("a\0", 2);
    const std::string high("\x3D\xD8", 2);                  // U+1F600's high surrogate (LE)
    const std::string rest("\x00\xDE" "b\0\n\0", 6);         // its low surrogate, then "b\n"
    WriteAll(p, bom + a + high);
    double clock = 0.0;                                      // each save runs past editor.text.recentWriteSeconds
    TextDocumentServices services;
    services.now = [&] { return clock; };
    auto doc = OpenOrFail(p, services);
    REQUIRE(doc->Encoding() == Arcane::Text::TextEncoding::Utf16LE);
    REQUIRE(TextOf(*doc) == "a");
    REQUIRE(doc->Synced().stamp.size == 4u);                 // short of the held stub
    AppendAll(p, rest);
    doc->PollDisk();
    CHECK(TextOf(*doc) == "a\xF0\x9F\x98\x80" "b\n");
    CHECK(doc->Synced().stamp.size == 12u);                 // 4 + the 8 tail bytes (the stub included)
    CHECK(doc->AppendCount() == 1u);
    const std::string file = bom + a + high + rest;
    REQUIRE(Read(p) == file);

    clock += 3600.0;
    CHECK(doc->Save());                                      // a clean save: the same bytes, the stub not repeated
    CHECK(Read(p) == file);
    CHECK(doc->Synced().stamp.size == file.size());
    CHECK(SameStamp(doc->Synced().stamp, StatFile(p)));

    AppendAll(p, "c");                                       // half of 'c': held, not appended
    doc->PollDisk();
    CHECK(doc->AppendCount() == 1u);
    Type(*doc, 1, "d");
    clock += 3600.0;
    CHECK(doc->Save());
    const std::string saved = bom + std::string("a\0d\0", 4) + high + rest + "c";
    CHECK(Read(p) == saved);                                 // the writer's half character survives the save
    CHECK(doc->Synced().stamp.size == saved.size() - 1u);   // the synced state stops short of it
    CHECK(doc->Synced().selfSave.size == saved.size());
    for (int i = 0; i < 3; ++i)
        doc->PollDisk();                                     // our own save: nothing to do
    CHECK(doc->Banner().kind == TextBannerKind::None);
    CHECK(doc->AppendCount() == 1u);
    CHECK(doc->Synced().stamp.size == saved.size() - 1u);
    AppendAll(p, std::string(1, '\0'));                      // the other half of 'c'
    doc->PollDisk();
    CHECK(TextOf(*doc) == "ad\xF0\x9F\x98\x80" "b\nc");
    CHECK(doc->AppendCount() == 2u);
    CHECK(doc->Synced().stamp.size == saved.size() + 1u);
    CHECK_FALSE(doc->Dirty());
    clock += 3600.0;
    CHECK(doc->Save());
    CHECK(Read(p) == saved + std::string(1, '\0'));          // no byte written twice
}

// Controller carry (d): a Save As onto the document's OWN file is a save of it -- the
// Follow and recent-write guards apply as they do to Save.
TEST_CASE("external change: Save As onto the document's own file keeps the follow and recent-write guards", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-saveasself");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "line 1\n");
    auto doc = OpenOrFail(p);
    doc->SetFollow(true);
    Type(*doc, 0, "x");
    CHECK_FALSE(doc->SaveAs(p));                             // the same file: it asks first, as Save does
    CHECK(doc->Banner().kind == TextBannerKind::SaveHolders);
    CHECK(Read(p) == "line 1\n");
    doc->ApplyBannerAction(A::Cancel);
    doc->SetFollow(false);
    doc->NoteExternalWrite();
    CHECK_FALSE(doc->SaveAs(p));
    CHECK(doc->Banner().kind == TextBannerKind::SaveHolders);
    CHECK(Read(p) == "line 1\n");
    doc->ApplyBannerAction(A::SaveAnyway);
    CHECK(Read(p) == "xline 1\n");
    CHECK_FALSE(doc->Dirty());

    const std::filesystem::path q = s.dir / "copy.log";      // another existing file: the guards are the document's own
    WriteAll(q, "old\n");
    doc->SetFollow(true);
    Type(*doc, 0, "y");
    CHECK(doc->SaveAs(q));
    CHECK(Read(q) == "yxline 1\n");
}

// Controller carry (e): the self-save fingerprint's mtime is what StatFile reports for
// the file the save left -- after the atomic replace and after an in-place write -- so
// polls after either see the same stamp: no banner, no reload, no append.
TEST_CASE("external change: the self-save stamp equals the file's stat after an atomic and an in-place save", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-selfstamp");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "x\n");
    auto doc = OpenOrFail(p);
    int calls = 0;
    const auto pollQuietly = [&]
    {
        const std::uint64_t changeId = doc->Buffer().ChangeId();
        const bool canUndo = doc->Buffer().CanUndo();
        calls = 0;
        doc->SetOutsideChangeHook([&] { ++calls; });
        for (int i = 0; i < 4; ++i)
            doc->PollDisk();
        doc->SetOutsideChangeHook({});
        CHECK(calls == 0);                                   // no reload and no append ran
        CHECK(doc->Banner().kind == TextBannerKind::None);
        CHECK(doc->Buffer().ChangeId() == changeId);
        CHECK(doc->Buffer().CanUndo() == canUndo);
        CHECK(doc->AppendCount() == 0u);
        CHECK_FALSE(doc->Dirty());
    };

    Type(*doc, 0, "y");
    REQUIRE(doc->Save());                                    // atomic: temp + ReplaceFileW
    const FileStamp atomic = StatFile(p);
    CHECK(doc->Synced().selfSave.size == atomic.size);
    CHECK(doc->Synced().selfSave.mtime == atomic.mtime);
    CHECK(SameStamp(doc->Synced().stamp, atomic));
    pollQuietly();

    doc->SetFollow(true);                                    // the holders banner offers Overwrite in place
    Type(*doc, 0, "z");
    REQUIRE(doc->RequestSave() == SaveGestureResult::Deferred);
    doc->ApplyBannerAction(A::OverwriteInPlace);
    REQUIRE_FALSE(doc->Dirty());
    CHECK(Read(p) == "zyx\n");
    const FileStamp inPlace = StatFile(p);
    CHECK(doc->Synced().selfSave.size == inPlace.size);
    CHECK(doc->Synced().selfSave.mtime == inPlace.mtime);
    CHECK(SameStamp(doc->Synced().stamp, inPlace));
    pollQuietly();
    CHECK(TextOf(*doc) == "zyx\n");
}

// Controller carry (f): the poll stats the CANONICAL path. A file symlink's own stat
// (Win32 GetFileAttributesExW does not follow it) is not the file's.
TEST_CASE("external change: a document opened through a file symlink polls the file it points at", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-symlink");
    const std::filesystem::path target = s.dir / "real.log";
    const std::filesystem::path link = s.dir / "link.log";
    WriteAll(target, "one\n");
    std::error_code ec;
    std::filesystem::create_symlink(target, link, ec);
    if (ec)
        SKIP("cannot create a file symlink here (Windows needs Developer Mode or SeCreateSymbolicLinkPrivilege): " << ec.message());
    auto doc = OpenOrFail(link);
    REQUIRE(doc->CanonicalPath().filename() == "real.log");
    doc->PollDisk();
    CHECK(doc->Banner().kind == TextBannerKind::None);
    AppendAll(target, "two\n");
    doc->PollDisk();
    CHECK(TextOf(*doc) == "one\ntwo\n");
    CHECK(doc->AppendCount() == 1u);
    Settle(*doc);
    CHECK(TextOf(*doc) == "one\ntwo\n");
    CHECK(doc->Banner().kind == TextBannerKind::None);
}

#if defined(_WIN32)   // the read-only target is set through the Win32 attribute
// Controller carry (c): a reload replaces the banner, so a failed Save As's target goes
// with it -- no later button, and no read-only prompt, acts on that target.
TEST_CASE("external change: a reload drops a failed Save As's target", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-pendingsaveas");
    const std::filesystem::path p = s.dir / "a.txt";
    const std::filesystem::path t = s.dir / "ro.txt";
    WriteAll(p, "a\n");
    WriteAll(t, "ro\n");
    REQUIRE(::SetFileAttributesW(t.c_str(), FILE_ATTRIBUTE_READONLY));
    struct Writable
    {
        std::filesystem::path p;
        ~Writable() { ::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); }
    } const writable{ t };
    std::filesystem::path asked;
    TextDocumentServices services;
    services.readOnlyReason = [&](const std::filesystem::path& f) { asked = f; return std::string("locked"); };
    auto doc = OpenOrFail(p, services);
    CHECK_FALSE(doc->SaveAs(t));
    REQUIRE(doc->Banner().kind == TextBannerKind::SaveReadOnly);
    REQUIRE(asked == *CanonicalFilePath(t));

    WriteAll(p, "changed on disk\n");
    Settle(*doc);                                            // clean: reloaded silently
    REQUIRE(TextOf(*doc) == "changed on disk\n");
    CHECK(doc->Banner().kind == TextBannerKind::None);
    doc->ApplyBannerAction(A::ConfirmRemoveReadOnly);        // stray buttons: no save banner is up
    doc->ApplyBannerAction(A::Retry);
    CHECK(Read(t) == "ro\n");
    CHECK((StatFile(t).attributes & FILE_ATTRIBUTE_READONLY) != 0);
    doc->ApplyBannerAction(A::RemoveReadOnlyAndSave);        // the reason prompt asks about...
    CHECK(asked == doc->CanonicalPath());                    // ...this document's own file, not the old target
}
#endif   // _WIN32

// Fix round 1 (I1): m_heldRaw is "the incomplete bytes past the synced end, as last
// observed" -- an append sets it to the tail's incomplete rest, a replacement clears it,
// and a Save As elsewhere never carries it.
TEST_CASE("external change: a held partial UTF-8 byte completed under the dirty banner is not saved again", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-heldutf8dirty");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "a\n");
    double clock = 0.0;
    TextDocumentServices services;
    services.now = [&] { return clock; };
    auto doc = OpenOrFail(p, services);
    Type(*doc, 0, "x");
    AppendAll(p, "\xE2");                                   // the first byte of U+20AC
    doc->PollDisk();
    CHECK(doc->Banner().kind == TextBannerKind::None);       // a partial character is no change yet
    AppendAll(p, "\x82\xAC\n");                             // the writer completes it
    doc->PollDisk();
    REQUIRE(doc->Banner().kind == TextBannerKind::ChangedOnDisk);
    doc->ApplyBannerAction(A::KeepMine);
    clock += 3600.0;
    CHECK(doc->Save());                                      // Keep mine: the save overwrites the disk on purpose
    CHECK(Read(p) == "xa\n");                                // no stray 0xE2 after the body
    CHECK(doc->Synced().stamp.size == 3u);
    CHECK(SameStamp(doc->Synced().stamp, StatFile(p)));
    Type(*doc, 0, "y");
    CHECK(doc->Save());
    CHECK(Read(p) == "yxa\n");                               // and none on any later save
}

TEST_CASE("external change: a held partial byte goes with a deleted file -- Save recreates it without it", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-helddeleted");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "a\n");
    auto doc = OpenOrFail(p);
    AppendAll(p, "\xE2");
    doc->PollDisk();                                         // held
    std::filesystem::remove(p);
    Settle(*doc);
    REQUIRE(doc->Banner().kind == TextBannerKind::DeletedOnDisk);
    Type(*doc, 0, "x");
    CHECK(doc->Save());
    CHECK(Read(p) == "xa\n");
}

TEST_CASE("external change: Save As to another file never copies a held partial character", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-heldsaveas");
    const std::filesystem::path p = s.dir / "game.log";
    const std::filesystem::path q = s.dir / "copy.log";
    WriteAll(p, "a\n");
    auto doc = OpenOrFail(p);
    AppendAll(p, "\xE2");
    doc->PollDisk();                                         // held for the OWN file only
    Type(*doc, 0, "x");
    CHECK(doc->SaveAs(q));
    CHECK(Read(q) == "xa\n");
    CHECK(doc->Synced().stamp.size == 3u);
    Type(*doc, 0, "y");
    CHECK(doc->Save());
    CHECK(Read(q) == "yxa\n");                               // nor does a later save of the copy
    CHECK(Read(p) == "a\n\xE2");                             // the original is untouched
}

// Fix round 1 (M1): growth seen while a save banner is up never replaces it -- Save
// anyway stays reachable; the change shows once that banner closes.
TEST_CASE("external change: a save banner stays up while the followed file grows; the change shows once it closes", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-savebannerstays");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "line 1\n");
    auto doc = OpenOrFail(p);
    doc->SetFollow(true);
    Type(*doc, 0, "mine ");
    REQUIRE(doc->RequestSave() == SaveGestureResult::Deferred);
    REQUIRE(doc->Banner().kind == TextBannerKind::SaveHolders);
    AppendAll(p, "line 2\n");
    doc->PollDisk();
    CHECK(doc->Banner().kind == TextBannerKind::SaveHolders);
    doc->ApplyBannerAction(A::SaveAnyway);
    CHECK_FALSE(doc->Dirty());
    CHECK(Read(p) == "mine line 1\n");

    Type(*doc, 0, "more ");
    REQUIRE(doc->RequestSave() == SaveGestureResult::Deferred);
    AppendAll(p, "line 3\n");
    doc->PollDisk();
    CHECK(doc->Banner().kind == TextBannerKind::SaveHolders);
    doc->ApplyBannerAction(A::Cancel);
    CHECK(doc->Banner().kind == TextBannerKind::None);
    doc->PollDisk();
    CHECK(doc->Banner().kind == TextBannerKind::ChangedOnDisk);
}

// Fix round 1 (M2): a reload that cannot read the file says so once per disk state,
// not on every second poll.
TEST_CASE("external change: a failed reload says so once per disk state", "[text-doc]")
{
    const ScratchDir s("arcane-te2-ext-reloadnote");
    const std::filesystem::path p = s.dir / "big.log";
    WriteAll(p, "small\n");
    auto doc = OpenOrFail(p);
    Arcane::Test::SkipIfCompiledOut("editor.text.openMaxMB");   // R3-11: Dev, compiled out of Dist
    const Arcane::Test::ScopedCodeRung limit("editor.text.openMaxMB", Arcane::CVarValue::UInt32(1u));
    WriteAll(p, std::string(2u * 1024u * 1024u, 'a'));
    Settle(*doc);
    CHECK(doc->Note().find("openMaxMB") != std::string::npos);
    CHECK(TextOf(*doc) == "small\n");
    doc->ShowNote("");
    for (int i = 0; i < 3; ++i)
        Settle(*doc);
    CHECK(doc->Note().empty());                              // the same disk state: not said again
    WriteAll(p, std::string(3u * 1024u * 1024u, 'b'));       // a new state
    Settle(*doc);
    CHECK(doc->Note().find("openMaxMB") != std::string::npos);
}
