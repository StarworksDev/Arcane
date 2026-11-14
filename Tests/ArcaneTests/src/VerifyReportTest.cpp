// VerifyReport: probe parsing, evaluation against a captured frame, and JSON
// emission -- the pure-CPU half of the headless-verify path (no GPU, no
// device, no window; [verify] never touches [gpu]). This is the boundary
// between the engine tier and the separate Servitor package, which parses
// the JSON this produces without linking the engine.
#include <Arcane/Host/VerifyReport.hpp>

#include <Arcane/Base/ForeignModules.hpp>   // ForeignModules::Match -- what SetForeignModules takes (schemaVersion 10)
#include <Arcane/Config/CVarRegistry.hpp>     // schema 14: the cvarSets echo reads the published value

#include <Json.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>   // SetVisibility's gpuVisible: nullopt is "no readback completed" (schemaVersion 9)
#include <sstream>
#include <string>
#include <vector>

// The three TEST_CASEs immediately below are the Task-7 brief's original
// pinned cases, UPDATED for the fix-round rename: the brief's "luma" probe
// tested the unweighted (R+G+B)/765 sum, which is now named "brightness"
// (see VerifyReport.hpp's ProbeKind comment for why -- it is not perceptual).
// "luma@640,360" is kept as a second assertion in the first case below so the
// new kind's grammar gets the same pinned coverage the old one had.
TEST_CASE("verify: probe specs parse, and malformed ones are refused", "[verify]")
{
    std::string err;
    const auto brightness = Arcane::ParseProbe("brightness@640,360", err);
    REQUIRE(brightness.has_value());
    CHECK(brightness->kind == Arcane::ProbeKind::Brightness);
    CHECK(brightness->x == 640);
    CHECK(brightness->y == 360);

    // Luma is a second, distinct positional kind (Rec.709, added alongside
    // the rename) -- same grammar, same refusal rules, exercised here too.
    const auto luma = Arcane::ParseProbe("luma@640,360", err);
    REQUIRE(luma.has_value());
    CHECK(luma->kind == Arcane::ProbeKind::Luma);
    CHECK(luma->x == 640);
    CHECK(luma->y == 360);

    const auto census = Arcane::ParseProbe("census", err);
    REQUIRE(census.has_value());
    CHECK(census->kind == Arcane::ProbeKind::Census);

    CHECK_FALSE(Arcane::ParseProbe("census@1,2", err).has_value());        // args to an argless kind
    CHECK_FALSE(Arcane::ParseProbe("brightness", err).has_value());        // kind missing its args
    CHECK_FALSE(Arcane::ParseProbe("brightness@-1,2", err).has_value());   // negative is a typo
    CHECK_FALSE(Arcane::ParseProbe("bogus@1,2", err).has_value());         // unknown kind
    CHECK_FALSE(err.empty());
}

TEST_CASE("verify: a brightness probe reads the capture and lands in the JSON", "[verify]")
{
    // 2x1 capture: black pixel, white pixel.
    const std::vector<unsigned char> rgba = { 0,0,0,255,  255,255,255,255 };

    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", /*framesRendered=*/5, "frames-complete");
    rep.SetCapture(2, 1, rgba);

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("brightness@0,0", err), *Arcane::ParseProbe("brightness@1,0", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    // The report is the boundary between the engine tier and the Servitor
    // package, which parses this file without linking the engine -- so the
    // version is part of the contract, not decoration -- bumped to 2 by
    // Task 8's --compare/--bless block.
    CHECK(doc["schemaVersion"] == 15);
    CHECK(doc["backend"] == "D3D12");
    CHECK(doc["mode"] == "headless");
    CHECK(doc["framesRendered"] == 5);
    CHECK(doc["exitReason"] == "frames-complete");
    REQUIRE(doc["probes"].size() == 2);
    CHECK(doc["probes"][0]["kind"] == "brightness");
    CHECK(doc["probes"][0]["value"].get<double>() == Catch::Approx(0.0).margin(0.01));
    CHECK(doc["probes"][1]["value"].get<double>() == Catch::Approx(1.0).margin(0.01));
}

TEST_CASE("verify: an out-of-bounds probe reports a fact, it does not crash", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 1, "frames-complete");
    rep.SetCapture(2, 1, { 0,0,0,255, 255,255,255,255 });
    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("brightness@99,99", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    REQUIRE(doc["probes"].size() == 1);
    CHECK(doc["probes"][0].contains("error"));
    CHECK_FALSE(doc["probes"][0].contains("value"));
}

TEST_CASE("verify: brightness and luma diverge on a pure-green pixel -- the whole point of the rename", "[verify]")
{
    // Pure green: brightness (unweighted) reads the same ~0.33 it would for
    // pure red or pure blue -- exactly the blind spot that made "luma" the
    // wrong name for it. Luma (Rec.709, G weighted 0.7152) reads far higher.
    // If a future change ever made these two agree again, the rename would
    // have bought nothing -- this is the test that catches that.
    const std::vector<unsigned char> rgba = { 0, 255, 0, 255 };   // 1x1, pure green
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 1, "frames-complete");
    rep.SetCapture(1, 1, rgba);

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("brightness@0,0", err), *Arcane::ParseProbe("luma@0,0", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const double brightnessValue = doc["probes"][0]["value"].get<double>();
    const double lumaValue       = doc["probes"][1]["value"].get<double>();

    CHECK(brightnessValue == Catch::Approx(255.0 / 765.0).margin(0.01));   // ~0.333
    CHECK(lumaValue       == Catch::Approx(0.7152).margin(0.01));          // Rec.709 G weight
    CHECK(lumaValue - brightnessValue > 0.3);   // clearly, not marginally, different
}

// ---------------------------------------------------------------------------
// Coverage beyond the pinned Task-7 cases above: the remaining probe kinds,
// WriteTo, and -- the one that matters most -- a sweep that would actually
// FAIL if the value/entity-xor-error invariant ever broke, rather than
// merely happening to hold for whichever cases someone thought to write.
// ---------------------------------------------------------------------------

TEST_CASE("verify: rgba probe reads all four channels", "[verify]")
{
    const std::vector<unsigned char> rgba = { 10, 20, 30, 40 };   // 1x1 capture
    Arcane::VerifyReport rep;
    rep.SetRun("Vulkan", 1, "frames-complete");
    rep.SetCapture(1, 1, rgba);

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("rgba@0,0", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& v = doc["probes"][0]["value"];
    CHECK(v["r"] == 10);
    CHECK(v["g"] == 20);
    CHECK(v["b"] == 30);
    CHECK(v["a"] == 40);
}

// Fix 3 (final fix wave): "windowed" is GONE, not just untested. It used to
// be reachable only by calling SetRun's old bool `offscreen` parameter with
// false directly -- never through any live host, since HostConfig::Parse
// refuses --report without --headless unconditionally, for every host. That
// made "windowed" a value an out-of-process consumer (the Servitor package
// this JSON is the boundary for) would have had to handle for a state no
// real run could ever produce. SetRun no longer takes the parameter at all,
// so this is now a compile-time guarantee, not just a runtime one -- ToJson
// always emits one value.
//
// THAT VALUE IS NOW "headless", not "offscreen" (schemaVersion 3): the MODE is
// named --headless on every host's command line, and "offscreen" is the
// TECHNIQUE that mode happens to render with (CreateOffscreen, IsOffscreen).
// A wire value an out-of-process consumer switches on must carry the mode's
// own word, and a schemaVersion bump is exactly the versioned moment at which
// changing one is legitimate.
TEST_CASE("verify: mode is always headless -- there is no windowed report", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 42, "window-closed");
    const auto doc = nlohmann::json::parse(rep.ToJson());
    CHECK(doc["mode"] == "headless");
    CHECK(doc["framesRendered"] == 42);
    CHECK(doc["exitReason"] == "window-closed");
}

TEST_CASE("verify: a census probe reads AddCensus's data when set, and refuses when not", "[verify]")
{
    std::string err;

    // Not set: an honest refusal, not zeros that would read as a measured
    // empty scene.
    {
        Arcane::VerifyReport rep;
        rep.SetRun("D3D12", 1, "frames-complete");
        rep.Evaluate({ *Arcane::ParseProbe("census", err) });
        const auto doc = nlohmann::json::parse(rep.ToJson());
        CHECK(doc["probes"][0].contains("error"));
        CHECK_FALSE(doc["probes"][0].contains("value"));
        CHECK_FALSE(doc.contains("census"));   // no top-level census either
    }

    // Set: the census probe's value matches the top-level census object,
    // both sourced from the same AddCensus call.
    {
        Arcane::VerifyReport rep;
        rep.SetRun("D3D12", 1, "frames-complete");
        rep.AddCensus(/*spriteReferenced=*/4, /*spriteBound=*/1, /*postReferenced=*/false,
                      /*postBound=*/false, /*meshReferenced=*/1, /*meshBound=*/1);
        rep.Evaluate({ *Arcane::ParseProbe("census", err) });
        const auto doc = nlohmann::json::parse(rep.ToJson());

        REQUIRE(doc.contains("census"));
        CHECK(doc["census"]["spriteReferenced"] == 4);
        CHECK(doc["census"]["spriteBound"] == 1);
        CHECK(doc["census"]["postReferenced"] == false);
        CHECK(doc["census"]["postBound"] == false);
        CHECK(doc["census"]["meshReferenced"] == 1);
        CHECK(doc["census"]["meshBound"] == 1);

        const auto& probeValue = doc["probes"][0]["value"];
        CHECK_FALSE(doc["probes"][0].contains("error"));
        CHECK(probeValue["spriteReferenced"] == 4);
        CHECK(probeValue["meshBound"] == 1);
    }
}

// ---- F3 plan 1 T8 / plan 2 T5: schemaVersion 9 -- `visibility` ----
// The hosts' GpuSceneFrame counts, carried beside the census so a headless
// witness can assert "the 3D scene had N drawables, M coarse-visible, K
// batches". Plan 2 added `transparentRows` (the direct records the indirect
// path never draws) and made `gpuVisible` the GPU CULL's own asynchronously
// read-back count -- `null` until one completes, never the CPU's coarse count
// wearing the GPU's name, which is what schemaVersion 8 emitted.

TEST_CASE("VerifyReport: SetVisibility emits the visibility block", "[verify]")
{
    Arcane::VerifyReport report;
    report.SetRun("d3d12", 1, "frames");
    report.SetVisibility(12, 7, 3, 5, /*transparentRows*/ 2, /*gpuVisible*/ 6);
    const nlohmann::json j = nlohmann::json::parse(report.ToJson());
    REQUIRE(j.contains("visibility"));
    CHECK(j["visibility"]["total"] == 12);
    CHECK(j["visibility"]["coarseVisible"] == 7);
    CHECK(j["visibility"]["gpuVisible"] == 6);
    CHECK(j["visibility"]["batches"] == 3);
    CHECK(j["visibility"]["draws"] == 5);
    CHECK(j["visibility"]["transparentRows"] == 2);
    // The six values above are what this case can pin: that each argument
    // reaches its own key, distinctly (hence six different literals -- a
    // transposed pair would show up here). The `draws == batches +
    // transparentRows` IDENTITY is a fact about BuildGpuSceneFrame, not about
    // this component -- VerifyReport is handed those numbers and states them.
    // Asserting it here would be arithmetic on this case's own literals; it is
    // asserted where it can actually fail, against live frames, in
    // GpuSceneCullTest.cpp's fixture-shape block.

    // Absence must be absence (the contract capture/census/compare/settle/
    // viewMode keep): a report that never saw a frame carries no block a
    // consumer could mistake for a measured empty scene.
    Arcane::VerifyReport silent;
    silent.SetRun("d3d12", 1, "frames");
    CHECK_FALSE(nlohmann::json::parse(silent.ToJson()).contains("visibility"));
}

TEST_CASE("VerifyReport: gpuVisible is null until a readback has completed", "[verify]")
{
    // THE WHOLE POINT OF THE 9 BUMP. Through schemaVersion 8 this field was
    // emitted as a copy of coarseVisible, so every report claimed the GPU had
    // agreed with the CPU whether or not anything had asked it. A run whose
    // readback ring was never armed -- or whose frames were all still in
    // flight -- now says so, with the key PRESENT and null: "not measured" is
    // a different fact from "this report carries no visibility at all", which
    // is what an absent block means.
    Arcane::VerifyReport report;
    report.SetRun("vulkan", 3, "frames-complete");
    report.SetVisibility(12, 7, 3, 3, /*transparentRows*/ 0, /*gpuVisible*/ std::nullopt);
    const nlohmann::json j = nlohmann::json::parse(report.ToJson());
    REQUIRE(j.contains("visibility"));
    REQUIRE(j["visibility"].contains("gpuVisible"));
    CHECK(j["visibility"]["gpuVisible"].is_null());
    CHECK_FALSE(j["visibility"]["gpuVisible"] == 7);   // never the coarse count
    CHECK(j["visibility"]["coarseVisible"] == 7);      // ...which is still reported, as itself
}

TEST_CASE("VerifyReport: a completed readback that disagrees with the CPU is reported as it is", "[verify]")
{
    // The report STATES facts, it does not reconcile them. A GPU count that
    // differs from the coarse count is exactly what a witness needs to see --
    // clamping, averaging or preferring one of the two here would hide the
    // only signal the asynchronous oracle exists to produce.
    Arcane::VerifyReport report;
    report.SetRun("d3d12", 9, "frames-complete");
    report.SetVisibility(40, 31, 4, 6, /*transparentRows*/ 2, /*gpuVisible*/ 0);
    const nlohmann::json j = nlohmann::json::parse(report.ToJson());
    CHECK(j["visibility"]["gpuVisible"] == 0);         // a zero is a measurement, not an absence
    CHECK_FALSE(j["visibility"]["gpuVisible"].is_null());
    CHECK(j["visibility"]["coarseVisible"] == 31);
}

TEST_CASE("verify: a pick probe is an honest refusal when SetPick was never called -- no fabricated entity id", "[verify]")
{
    // Task 9 gave Pick a real channel (SetPick), unlike Task 7 where none
    // existed at all. But a run that never armed a pick@ readback (or a
    // caller that evaluates before calling SetPick(), same as the header's
    // "call setters before Evaluate" contract for SetCapture/AddCensus) must
    // still refuse honestly rather than reporting a fabricated id -- this is
    // the same invariant Census's "not set" case upholds. Stays an error even
    // with a capture set, so an agent never mistakes "no pick armed" for
    // "measured zero".
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 1, "frames-complete");
    rep.SetCapture(1, 1, { 1, 2, 3, 4 });

    std::string err;
    const auto probe = Arcane::ParseProbe("pick@0,0", err);
    REQUIRE(probe.has_value());
    rep.Evaluate({ *probe });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    CHECK(doc["probes"][0]["kind"] == "pick");
    CHECK(doc["probes"][0].contains("error"));
    CHECK_FALSE(doc["probes"][0].contains("value"));
    CHECK_FALSE(doc["probes"][0].contains("entity"));
}

TEST_CASE("verify: FirstPickProbe finds the first pick@ spec among raw probes, skipping non-pick and malformed ones", "[verify]")
{
    CHECK_FALSE(Arcane::FirstPickProbe({}).has_value());
    CHECK_FALSE(Arcane::FirstPickProbe({ "brightness@0,0", "census" }).has_value());

    const auto found = Arcane::FirstPickProbe({ "brightness@0,0", "pick@640,360", "pick@1,1" });
    REQUIRE(found.has_value());
    CHECK(found->kind == Arcane::ProbeKind::Pick);
    CHECK(found->x == 640);
    CHECK(found->y == 360);

    // A malformed entry ahead of a real pick@ spec is skipped, not fatal --
    // the real parse-and-log pass (RuntimeApp.cpp's ShutdownGraphPath)
    // reports that malformed one separately; this helper only answers "is
    // there a pick request" and must not double that log.
    const auto skipsMalformed = Arcane::FirstPickProbe({ "bogus@1,2", "pick@10,20" });
    REQUIRE(skipsMalformed.has_value());
    CHECK(skipsMalformed->x == 10);
    CHECK(skipsMalformed->y == 20);
}

TEST_CASE("verify: SetPick(landed=false), surface UNKNOWN (no width/height given), reports the combined NO READBACK LANDED wording", "[verify]")
{
    // surfaceWidth/surfaceHeight default to 0/0 -- the "unknown" sentinel --
    // so this exercises the fallback branch: VerifyReport cannot tell
    // out-of-range from too-short without a real surface size, and says so
    // honestly rather than guessing.
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.SetPick(/*armedX=*/640, /*armedY=*/360, /*landed=*/false,
                /*hitProxyId=*/0, /*resolved=*/false, "", "");

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@640,360", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    REQUIRE(entry.contains("error"));
    CHECK_FALSE(entry.contains("entity"));
    CHECK(entry["error"].get<std::string>().find("NO READBACK LANDED") != std::string::npos);
}

// ---------------------------------------------------------------------------
// Fix round 1's design question: "is 'no capture was ever set' the same
// condition as 'the requested pixel is outside the capture'?" -- no. Applied
// to Pick: "the readback never landed" (too short) and "the pixel is outside
// the surface" (structural, can never land) are two different facts, and an
// agent needs to tell them apart -- exactly the split Brightness/Luma/Rgba's
// ReadTexel already makes between "no capture set" and "pixel outside
// capture". These two cases pin that split for Pick.
// ---------------------------------------------------------------------------

TEST_CASE("verify: SetPick(landed=false), surface KNOWN and the armed pixel is inside it, still reports the too-short wording", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.SetPick(640, 360, /*landed=*/false, 0, false, "", "", /*surfaceWidth=*/1280, /*surfaceHeight=*/720);

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@640,360", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    REQUIRE(entry.contains("error"));
    const std::string& msg = entry["error"].get_ref<const std::string&>();
    CHECK(msg.find("NO READBACK LANDED") != std::string::npos);
    CHECK(msg.find("too short") != std::string::npos);
    // The surface IS known and the pixel IS inside it, so this must NOT be
    // misreported as an out-of-range refusal.
    CHECK(msg.find("outside the") == std::string::npos);
}

TEST_CASE("verify: SetPick(landed=false), surface KNOWN and the armed pixel is OUTSIDE it, reports a distinct out-of-range fact, not the too-short wording", "[verify]")
{
    // pick@9999,9999 against a 1280x720 surface -- structurally can never
    // land no matter how many frames the run had. Must not be conflated with
    // "too short".
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.SetPick(9999, 9999, /*landed=*/false, 0, false, "", "", /*surfaceWidth=*/1280, /*surfaceHeight=*/720);

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@9999,9999", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    REQUIRE(entry.contains("error"));
    const std::string& msg = entry["error"].get_ref<const std::string&>();
    CHECK(msg.find("outside the 1280x720 surface") != std::string::npos);
    CHECK(msg.find("never land") != std::string::npos);
    // Distinct vocabulary from the too-short case -- an agent parsing this
    // must be able to tell the two apart without fragile substring games.
    CHECK(msg.find("too short") == std::string::npos);
}

TEST_CASE("verify: a background pick miss is a FACT (id 0 as the nil Guid), never an error", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.SetPick(20, 700, /*landed=*/true, /*hitProxyId=*/0, /*resolved=*/false, "", "");

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@20,700", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    CHECK_FALSE(entry.contains("error"));
    REQUIRE(entry.contains("entity"));
    CHECK(entry["entity"].is_null());
    CHECK(entry["id"] == "00000000-0000-0000-0000-000000000000");
    CHECK(entry["hitProxyId"] == 0);
}

TEST_CASE("verify: a resolved pick reports the durable name+Guid, and the raw hit-proxy separately", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.SetPick(640, 360, /*landed=*/true, /*hitProxyId=*/3, /*resolved=*/true,
                "TealQuad", "3f2504e0-4f89-11d3-9a0c-0305e82c3301");

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@640,360", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    CHECK_FALSE(entry.contains("error"));
    CHECK(entry["entity"] == "TealQuad");
    CHECK(entry["id"] == "3f2504e0-4f89-11d3-9a0c-0305e82c3301");
    CHECK(entry["hitProxyId"] == 3);
}

TEST_CASE("verify: a pick hit that could not resolve an Identity is an honest error, never a churny raw id", "[verify]")
{
    // hitProxyId is frame-scoped and meaningless across runs -- reporting it
    // under `id` (the field a durable-identity contract promises) would be a
    // stable-looking value that silently churns between runs. An error says
    // so instead.
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.SetPick(640, 360, /*landed=*/true, /*hitProxyId=*/3, /*resolved=*/false, "", "");

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@640,360", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    REQUIRE(entry.contains("error"));
    CHECK_FALSE(entry.contains("entity"));
    CHECK_FALSE(entry.contains("value"));
    CHECK(entry["error"].get<std::string>().find("Identity") != std::string::npos);
}

TEST_CASE("verify: a pick@ probe at a pixel other than the one armed refuses rather than answering the wrong question", "[verify]")
{
    // Only the FIRST pick@x,y spec in a run is ever armed (FirstPickProbe) --
    // a second, differently-positioned pick@ probe in the same run's --probe
    // list must not silently be answered with the FIRST one's hit-proxy.
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.SetPick(640, 360, /*landed=*/true, /*hitProxyId=*/3, /*resolved=*/true, "TealQuad", "guid");

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@10,10", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    REQUIRE(entry.contains("error"));
    CHECK_FALSE(entry.contains("entity"));
    CHECK(entry["error"].get<std::string>().find("never probed") != std::string::npos);
}

// ---------------------------------------------------------------------------
// Fix round 1, item 2: PickPixelInRange -- the out-of-range guard
// RuntimeApp.cpp uses BEFORE trusting NriGraphContext::ProbeId(), because
// --pick-probe's own out-of-range latch (m_probeOutOfRange) is keyed to the
// OLD flag's state and is never armed on this path. Without this guard,
// `pick@9999,9999` would confidently report the CLAMPED EDGE TEXEL's entity
// as if it were a measurement of the pixel actually asked about.
// ---------------------------------------------------------------------------

TEST_CASE("verify: PickPixelInRange accepts every pixel inside the surface, including its edges", "[verify]")
{
    CHECK(Arcane::PickPixelInRange(0, 0, 1280, 720));
    CHECK(Arcane::PickPixelInRange(1279, 719, 1280, 720));      // last valid texel, both axes
    CHECK(Arcane::PickPixelInRange(640, 360, 1280, 720));
}

TEST_CASE("verify: PickPixelInRange refuses the whole out-of-range family -- past either edge, and negative", "[verify]")
{
    CHECK_FALSE(Arcane::PickPixelInRange(1280, 0, 1280, 720));   // x == width (one past the last column)
    CHECK_FALSE(Arcane::PickPixelInRange(0, 720, 1280, 720));    // y == height (one past the last row)
    CHECK_FALSE(Arcane::PickPixelInRange(9999, 9999, 1280, 720));
    // Negative coordinates never reach here through ParseProbe (which only
    // accepts non-negative ones), but a caller that bypassed that parse must
    // not be answered either.
    CHECK_FALSE(Arcane::PickPixelInRange(-1, 0, 1280, 720));
    CHECK_FALSE(Arcane::PickPixelInRange(0, -1, 1280, 720));
}

// ---------------------------------------------------------------------------
// Fix round 1, item 4: the cheap mesh-pick mitigation. CollectPickables
// (PickEmit.hpp) only ever walks SpriteRenderer/Arcane::Collider2D entities -- a
// MeshRenderer entity is invisible to it -- so a hit is ALWAYS one of those
// two kinds, never a mesh. `pickableKinds` names that capability on every
// non-error pick result; `meshesNotPickable` additionally flags the run
// whenever the scene's own census (already carried by this function) reports
// a bound mesh, converting a silent wrong answer (e.g. Task 9's "Ground" for
// a teal MeshRenderer at the same screen position) into a visibly-qualified
// one.
// ---------------------------------------------------------------------------

TEST_CASE("verify: a resolved pick names its pickable kinds, and flags meshesNotPickable when the scene has a bound mesh", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.AddCensus(/*spriteReferenced=*/4, /*spriteBound=*/1, /*postReferenced=*/true,
                  /*postBound=*/true, /*meshReferenced=*/1, /*meshBound=*/1);
    rep.SetPick(640, 360, /*landed=*/true, /*hitProxyId=*/1, /*resolved=*/true,
                "Ground", "acd0708f-ffc1-47e9-a105-b10e0b3f8497");

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@640,360", err) });

    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    REQUIRE(entry.contains("pickableKinds"));
    CHECK(entry["pickableKinds"] == std::vector<std::string>{ "sprite", "collider2d" });
    REQUIRE(entry.contains("meshesNotPickable"));
    CHECK(entry["meshesNotPickable"] == true);
}

TEST_CASE("verify: meshesNotPickable is omitted, not false, when the scene's census carries no bound mesh", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.AddCensus(4, 1, false, false, /*meshReferenced=*/0, /*meshBound=*/0);
    rep.SetPick(640, 360, true, 1, true, "Ground", "acd0708f-ffc1-47e9-a105-b10e0b3f8497");

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@640,360", err) });

    // `doc` OWNS the parsed json; `entry` is a reference INTO it, not into a
    // temporary -- binding `const auto&` straight to `parse(...)["probes"][0]`
    // in one expression dangles (operator[] chained on a temporary does not
    // lifetime-extend it), which is exactly the bug fix round 1 found here.
    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    CHECK(entry.contains("pickableKinds"));       // always present on a result
    CHECK_FALSE(entry.contains("meshesNotPickable"));   // omitted, not `false`
}

TEST_CASE("verify: a background pick miss also carries pickableKinds -- the mitigation applies to both result branches", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.AddCensus(4, 1, true, true, 1, 1);
    rep.SetPick(20, 700, /*landed=*/true, /*hitProxyId=*/0, /*resolved=*/false, "", "");

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@20,700", err) });

    // `doc` OWNS the parsed json; `entry` is a reference INTO it, not into a
    // temporary -- binding `const auto&` straight to `parse(...)["probes"][0]`
    // in one expression dangles (operator[] chained on a temporary does not
    // lifetime-extend it), which is exactly the bug fix round 1 found here.
    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    CHECK(entry["entity"].is_null());
    REQUIRE(entry.contains("pickableKinds"));
    CHECK(entry["pickableKinds"] == std::vector<std::string>{ "sprite", "collider2d" });
    REQUIRE(entry.contains("meshesNotPickable"));
    CHECK(entry["meshesNotPickable"] == true);
}

TEST_CASE("verify: an error branch never carries pickableKinds -- it is a result-only field, not a blanket addition", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 60, "frames-complete");
    rep.AddCensus(4, 1, true, true, 1, 1);
    rep.SetPick(640, 360, /*landed=*/false, 0, false, "", "");   // NO READBACK LANDED

    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("pick@640,360", err) });

    // `doc` OWNS the parsed json; `entry` is a reference INTO it, not into a
    // temporary -- binding `const auto&` straight to `parse(...)["probes"][0]`
    // in one expression dangles (operator[] chained on a temporary does not
    // lifetime-extend it), which is exactly the bug fix round 1 found here.
    const auto doc = nlohmann::json::parse(rep.ToJson());
    const auto& entry = doc["probes"][0];
    REQUIRE(entry.contains("error"));
    CHECK_FALSE(entry.contains("pickableKinds"));
    CHECK_FALSE(entry.contains("meshesNotPickable"));
}

TEST_CASE("verify: every pick branch carries exactly one of entity or error, never both, never neither", "[verify]")
{
    // The XOR invariant, exercised across every branch Evaluate's Pick case
    // can take -- not just the ones the cases above happen to cover. If a
    // future edit ever sets both fields (or neither) on any of these, this
    // fails.
    std::string err;
    const auto spec           = *Arcane::ParseProbe("pick@640,360", err);
    const auto mismatchedSpec = *Arcane::ParseProbe("pick@1,1", err);

    auto checkXor = [](const nlohmann::json& entry)
    {
        const bool hasResult = entry.contains("value") || entry.contains("entity");
        const bool hasError  = entry.contains("error");
        CHECK(hasResult != hasError);
    };

    {   // SetPick never called.
        Arcane::VerifyReport rep;
        rep.SetRun("D3D12", 1, "frames-complete");
        rep.Evaluate({ spec });
        checkXor(nlohmann::json::parse(rep.ToJson())["probes"][0]);
    }
    {   // Mismatched pixel.
        Arcane::VerifyReport rep;
        rep.SetRun("D3D12", 1, "frames-complete");
        rep.SetPick(640, 360, true, 3, true, "X", "guid");
        rep.Evaluate({ mismatchedSpec });
        checkXor(nlohmann::json::parse(rep.ToJson())["probes"][0]);
    }
    {   // Not landed.
        Arcane::VerifyReport rep;
        rep.SetRun("D3D12", 1, "frames-complete");
        rep.SetPick(640, 360, false, 0, false, "", "");
        rep.Evaluate({ spec });
        checkXor(nlohmann::json::parse(rep.ToJson())["probes"][0]);
    }
    {   // Background miss.
        Arcane::VerifyReport rep;
        rep.SetRun("D3D12", 1, "frames-complete");
        rep.SetPick(640, 360, true, 0, false, "", "");
        rep.Evaluate({ spec });
        checkXor(nlohmann::json::parse(rep.ToJson())["probes"][0]);
    }
    {   // Hit, unresolved.
        Arcane::VerifyReport rep;
        rep.SetRun("D3D12", 1, "frames-complete");
        rep.SetPick(640, 360, true, 3, false, "", "");
        rep.Evaluate({ spec });
        checkXor(nlohmann::json::parse(rep.ToJson())["probes"][0]);
    }
    {   // Hit, resolved.
        Arcane::VerifyReport rep;
        rep.SetRun("D3D12", 1, "frames-complete");
        rep.SetPick(640, 360, true, 3, true, "X", "guid");
        rep.Evaluate({ spec });
        checkXor(nlohmann::json::parse(rep.ToJson())["probes"][0]);
    }
}

TEST_CASE("verify: every probe entry carries exactly one of value/entity or error, never both, never neither", "[verify]")
{
    // The invariant the whole report exists to uphold, exercised across every
    // kind and every set/unset combination of the data those kinds read --
    // brightness/luma/rgba with and without a capture, in and out of bounds;
    // census with and without AddCensus; pick, always refused here (SetPick
    // is never called in this sweep -- see the dedicated pick branch sweep
    // below for SetPick's own states). If a future edit to Evaluate() ever
    // sets both fields, or neither, on ANY branch --
    // not just the ones the pinned Task-7 cases happen to cover -- this fails.
    std::string err;
    const std::vector<Arcane::ProbeSpec> specs = {
        *Arcane::ParseProbe("brightness@0,0", err),
        *Arcane::ParseProbe("brightness@50,50", err),   // will be out of bounds
        *Arcane::ParseProbe("luma@0,0", err),
        *Arcane::ParseProbe("luma@50,50", err),          // out of bounds
        *Arcane::ParseProbe("rgba@0,0", err),
        *Arcane::ParseProbe("rgba@50,50", err),          // out of bounds
        *Arcane::ParseProbe("pick@0,0", err),            // always deferred
        *Arcane::ParseProbe("census", err),
    };

    for (const bool withCapture : { false, true })
    {
        for (const bool withCensus : { false, true })
        {
            Arcane::VerifyReport rep;
            rep.SetRun("D3D12", 1, "frames-complete");
            if (withCapture)
                rep.SetCapture(2, 2, { 0,0,0,255, 10,10,10,255, 20,20,20,255, 30,30,30,255 });
            if (withCensus)
                rep.AddCensus(1, 1, false, false, 1, 1);

            rep.Evaluate(specs);
            const auto doc = nlohmann::json::parse(rep.ToJson());
            REQUIRE(doc["probes"].size() == specs.size());
            for (const auto& entry : doc["probes"])
            {
                const bool hasResult = entry.contains("value") || entry.contains("entity");
                const bool hasError  = entry.contains("error");
                INFO("probe raw=" << entry["raw"].get<std::string>()
                     << " withCapture=" << withCapture << " withCensus=" << withCensus);
                CHECK(hasResult != hasError);
            }
        }
    }
}

TEST_CASE("verify: WriteTo round-trips through disk", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 3, "frames-complete");
    rep.SetCapture(1, 1, { 100, 150, 200, 255 });
    std::string err;
    rep.Evaluate({ *Arcane::ParseProbe("luma@0,0", err) });

    const auto path = (std::filesystem::temp_directory_path() / "arcane_verify_report_test.json").string();
    REQUIRE(rep.WriteTo(path));

    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream contents;
    contents << in.rdbuf();
    in.close();

    const auto doc = nlohmann::json::parse(contents.str());
    CHECK(doc["schemaVersion"] == 15);
    CHECK(doc["framesRendered"] == 3);

    std::remove(path.c_str());
}

TEST_CASE("verify: WriteTo fails, does not throw, when the path cannot be opened", "[verify]")
{
    Arcane::VerifyReport rep;
    rep.SetRun("D3D12", 1, "frames-complete");
    // A directory that does not exist -- std::ofstream cannot create the
    // intermediate path component, so the open fails.
    const auto path = (std::filesystem::temp_directory_path() /
                        "arcane_verify_report_test_missing_dir" / "report.json").string();
    CHECK_FALSE(rep.WriteTo(path));
}

// ---- Task 8: --compare/--bless inside the settle loop, report schema 2 ----

TEST_CASE("verify: the report schema is version 6 once settle facts exist", "[verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("dx12", 60, "frames-complete");
    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK(doc["schemaVersion"] == 15);
}

TEST_CASE("verify: a run with no --compare emits NO compare block", "[verify]")
{
    // Absence must be absence. An agent must be able to tell "no comparison was
    // asked for" from "a comparison ran and passed".
    Arcane::VerifyReport r;
    r.SetRun("dx12", 60, "frames-complete");
    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK_FALSE(doc.contains("compare"));
}

TEST_CASE("verify: a passing comparison reports its facts", "[verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("vulkan", 60, "frames-complete");
    r.SetCompare("runtime-scene", "shared",
                 "ReferenceProject/Verify/References/runtime-scene.png",
                 /*passed*/ true, /*diffCount*/ 0, /*diffRatio*/ 0.0,
                 /*maxDiffPixels*/ 0, /*sizesMismatch*/ false,
                 /*diffPath*/ "", /*errorMessage*/ "", /*maxLocalDifference*/ 0.0,
                 /*triedPaths*/ {});

    const auto doc = nlohmann::json::parse(r.ToJson());
    REQUIRE(doc.contains("compare"));
    CHECK(doc["compare"]["reference"] == "runtime-scene");
    CHECK(doc["compare"]["resolvedLevel"] == "shared");
    CHECK(doc["compare"]["passed"] == true);
    CHECK(doc["compare"]["diffCount"] == 0);
    // No diff artifact is written on success, so the field is empty, not absent.
    CHECK(doc["compare"]["diffPath"] == "");
}

TEST_CASE("verify: a failing comparison carries the count, the budget and the diff path", "[verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("dx12", 60, "compare-failed");
    r.SetCompare("editor-ui", "backend",
                 "ReferenceProject/Verify/References/dx12/editor-ui.png",
                 false, 1234, 0.0134, 0, false,
                 "ReferenceProject/Saved/Verify/editor-ui-dx12-diff.png",
                 "1234 pixels (ratio 0.013400 of all image pixels) are different.",
                 /*maxLocalDifference*/ 0.0, /*triedPaths*/ {});

    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK(doc["compare"]["passed"] == false);
    CHECK(doc["compare"]["diffCount"] == 1234);
    CHECK(doc["compare"]["maxDiffPixels"] == 0);
    CHECK(doc["compare"]["diffPath"] != "");
    CHECK(doc["exitReason"] == "compare-failed");
}

TEST_CASE("verify: a missing reference is its own resolvedLevel, not a zero-diff pass", "[verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("dx12", 60, "compare-missing-reference");
    r.SetCompare("brand-new", "none", "", false, 0, 0.0, 0, false, "",
                 "no reference image on disk; re-run with --bless to create one",
                 /*maxLocalDifference*/ 0.0, /*triedPaths*/ {});

    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK(doc["compare"]["resolvedLevel"] == "none");
    CHECK(doc["compare"]["passed"] == false);
    CHECK(doc["compare"]["diffCount"] == 0);   // NOT a pass despite zero diffs
}

TEST_CASE("verify: a --bless run's compare block reports a pass at the level it blessed to", "[verify]")
{
    // Not one of the brief's pinned cases -- added because SetCompare's
    // contract has to cover the --bless caller too (RuntimeApp::
    // ShutdownGraphPath calls it on every --compare run, blessed or not),
    // and nothing above exercises "passed because we just wrote the
    // reference", as opposed to "passed because it genuinely matched".
    Arcane::VerifyReport r;
    r.SetRun("dx12", 60, "compare-blessed");
    r.SetCompare("runtime-scene", "shared",
                 "ReferenceProject/Verify/References/runtime-scene.png",
                 /*passed*/ true, 0, 0.0, 0, false, "", "", /*maxLocalDifference*/ 0.0,
                 /*triedPaths*/ {});

    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK(doc["exitReason"] == "compare-blessed");
    CHECK(doc["compare"]["passed"] == true);
    CHECK(doc["compare"]["resolvedLevel"] == "shared");
}

// ---- Task 3: schemaVersion 3 -- the settle facts, and the headless mode ----

TEST_CASE("verify report: schemaVersion 9 carries settle facts and the headless mode", "[verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("D3D12", 60, "frames-complete");
    r.SetSettle(94, /*converged=*/false, Arcane::SettleBail::TimeoutBound,
                /*captureFailed=*/false);
    const auto doc = nlohmann::json::parse(r.ToJson());

    CHECK(doc["schemaVersion"] == 15);
    // The MODE's machine-readable name, in the mode's own word. Changed on this
    // bump because a schemaVersion bump is exactly when a wire value may change.
    CHECK(doc["mode"] == "headless");
    CHECK(doc["settleAttemptsUsed"] == 94);
    CHECK(doc["settleBailReason"] == "timeout-bound");
}

// NOT "reports its real count, not its budget" (fix round 1, item 4): this TU
// links neither host, and VerifyReport never sees a budget -- SetSettle(7, ...)
// yielding 7 is argument pass-through, so a case with that title could not fail
// for the reason the title gives. The budget-forging hazard lives in the hosts
// and is desk-checked there. What this case CAN pin is the converged ->
// "converged" mapping and that the count round-trips into the JSON at all.
TEST_CASE("verify report: a converged run maps to \"converged\" and round-trips its count", "[verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("D3D12", 60, "frames-complete");
    r.SetSettle(7, /*converged=*/true, Arcane::SettleBail::Keep, /*captureFailed=*/false);
    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK(doc["settleAttemptsUsed"] == 7);
    CHECK(doc["settleBailReason"] == "converged");
}

TEST_CASE("verify report: settle keys are ABSENT when settle was never asked for", "[verify]")
{
    // Absence-is-absence, the same contract SetCapture and SetCompare uphold:
    // an agent must be able to tell "not asked" from "asked and converged".
    Arcane::VerifyReport r;
    r.SetRun("D3D12", 60, "frames-complete");
    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK_FALSE(doc.contains("settleAttemptsUsed"));
    CHECK_FALSE(doc.contains("settleBailReason"));
}

TEST_CASE("verify report: the attempts bound is named when it governed", "[verify]")
{
    // The two bounds are DIFFERENT KNOBS -- "attempts-bound" says raise
    // --settle, "timeout-bound" says raise --settle-timeout. A report that
    // named the wrong one would send an agent to the knob that cannot help.
    Arcane::VerifyReport r;
    r.SetRun("vulkan", 60, "settle-not-converged");
    r.SetSettle(30, /*converged=*/false, Arcane::SettleBail::AttemptsBound,
                /*captureFailed=*/false);
    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK(doc["settleAttemptsUsed"] == 30);
    CHECK(doc["settleBailReason"] == "attempts-bound");
}

TEST_CASE("verify report: a broken capture path OUTRANKS whichever bound was spent", "[verify]")
{
    // No readback ever landed, so the loop never had two frames to compare and
    // NEITHER bound got a fair test. "capture-failed" is a different fact from
    // "the scene never stabilised" -- one is a broken capture path, the other a
    // genuinely unstable scene, and an agent has to tell them apart. So it wins
    // the ternary even though the bail decision itself still names a bound.
    Arcane::VerifyReport r;
    r.SetRun("dx12", 60, "settle-not-converged");
    r.SetSettle(30, /*converged=*/false, Arcane::SettleBail::AttemptsBound,
                /*captureFailed=*/true);
    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK(doc["settleBailReason"] == "capture-failed");
}

TEST_CASE("verify report: a run that died BEFORE the settle loop emits no settle keys", "[verify]")
{
    // FIX ROUND 1, ITEM 1 -- the case that used to emit a FALSE "timeout-bound".
    // A --compare reference that is missing or undecodable fails FAST, at
    // RuntimeApp::MainLoop's pre-loop resolve, before the settle loop runs even
    // once; device-lost, render-failed and validation-errors all exit the same
    // way. Such a run still has settleAttempts != 0, but the bail decision was
    // never evaluated, so SettleBail is untouched at Keep. Guarding emission on
    // the attempt count alone reported settleAttemptsUsed 0 with a
    // settleBailReason of "timeout-bound" -- an instruction to raise
    // --settle-timeout on a run that never spent one, for a fault that was
    // actually a missing file.
    //
    // No verdict, no keys. exitReason carries what really happened.
    Arcane::VerifyReport r;
    r.SetRun("dx12", 0, "compare-missing-reference");
    r.SetSettle(0, /*converged=*/false, Arcane::SettleBail::Keep, /*captureFailed=*/false);
    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK_FALSE(doc.contains("settleAttemptsUsed"));
    CHECK_FALSE(doc.contains("settleBailReason"));
    // The run's own account of itself is untouched -- absence here costs an
    // agent nothing it did not already have.
    CHECK(doc["exitReason"] == "compare-missing-reference");
}

TEST_CASE("verify report: captureFailed alone is not a verdict", "[verify]")
{
    // captureFailed is a QUALIFIER on a bail, not a verdict of its own: both
    // hosts write it only inside the bail branch, so SettleBail::Keep with
    // captureFailed set is an incoherent pair no run can produce ("no readback
    // landed when we gave up" + "we never gave up"). Pinned because the ranking
    // in ToJson puts captureFailed FIRST, and it would be easy to conclude from
    // that it can stand alone. It cannot -- the no-verdict rule wins.
    Arcane::VerifyReport r;
    r.SetRun("dx12", 12, "stopped-early");
    r.SetSettle(3, /*converged=*/false, Arcane::SettleBail::Keep, /*captureFailed=*/true);
    const auto doc = nlohmann::json::parse(r.ToJson());
    CHECK_FALSE(doc.contains("settleAttemptsUsed"));
    CHECK_FALSE(doc.contains("settleBailReason"));
}

TEST_CASE("verify report: schemaVersion is 15 and declares a supported range", "[host][verify]")
{
    // A RANGE plus a predicate, not a bare number: a consumer across the
    // Servitor boundary can then say "I understand 3..10" rather than "I
    // understand 10", and an unreadable result can be marked deliberately.
    STATIC_REQUIRE(Arcane::VerifyReport::kSchemaVersion == 15);
    STATIC_REQUIRE(Arcane::VerifyReport::kOldestSupportedSchemaVersion == 3);
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(3));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(4));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(5));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(6));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(7));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(8));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(9));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(10));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(11));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(12));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(13));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(14));
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(15));
    CHECK_FALSE(Arcane::VerifyReport::IsSupportedSchemaVersion(2));
    CHECK_FALSE(Arcane::VerifyReport::IsSupportedSchemaVersion(16));
    CHECK_FALSE(Arcane::VerifyReport::IsSupportedSchemaVersion(0));

    Arcane::VerifyReport r;
    r.SetRun("D3D12", 60, "frames-complete");
    const auto j = nlohmann::json::parse(r.ToJson());
    CHECK(j.at("schemaVersion").get<int>() == 15);
}

TEST_CASE("verify report: compare carries maxLocalDifference", "[host][verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("D3D12", 60, "frames-complete");
    r.SetCompare("runtime-scene", "backend", "refs/runtime-scene.png", false,
                 500, 0.01, 0, false, "diff.png", "500 pixels are different.",
                 0.75, /*triedPaths*/ {});

    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j.contains("compare"));
    CHECK(j["compare"].at("maxLocalDifference").get<double>() == Catch::Approx(0.75));
}

TEST_CASE("verify report: a run without --compare emits no maxLocalDifference", "[host][verify]")
{
    // The absence-must-be-absence contract: "not asked" and "asked, scored
    // zero" must not collapse into the same JSON.
    Arcane::VerifyReport r;
    r.SetRun("Vulkan", 60, "frames-complete");
    const auto j = nlohmann::json::parse(r.ToJson());
    CHECK_FALSE(j.contains("compare"));
}

// ---- Task 2 (host-witness-harness): schemaVersion 5 -- compare.triedPaths ----

TEST_CASE("schema 5: compare block carries triedPaths in try order", "[host][verify]")
{
    Arcane::VerifyReport r;
    r.SetCompare("runtime-scene", "none", "", false, 0, 0.0, 0, false, "",
                 "no reference resolved", 0.0,
                 { "Verify/References/vulkan/runtime-scene.png",
                   "Verify/References/runtime-scene.png" });
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == 15);
    REQUIRE(j["compare"]["triedPaths"].size() == 2);
    REQUIRE(j["compare"]["triedPaths"][0].get<std::string>()
            == "Verify/References/vulkan/runtime-scene.png");
}

TEST_CASE("schema 5: no compare, no triedPaths", "[host][verify]")
{
    Arcane::VerifyReport r;   // SetCompare never called
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE_FALSE(j.contains("compare"));
}

// ---- Core-DLL split, plan 1 Task 7: schemaVersion 6 -- the `worlds` array ----

TEST_CASE("schema 6: worlds carries one entry per live world, in host order", "[host][verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("vulkan", 60, "frames-complete");
    r.SetWorlds({ { "Client", false, 3, 2 }, { "DedicatedServer", true, 3, 3 } });
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == 15);
    REQUIRE(j.contains("worlds"));
    REQUIRE(j["worlds"].size() == 2);
    CHECK(j["worlds"][0].at("role") == "Client");
    CHECK(j["worlds"][0].at("hasAuthority") == false);
    CHECK(j["worlds"][0].at("entities") == 3);
    CHECK(j["worlds"][0].at("fixedUpdateSystems") == 2);
    CHECK(j["worlds"][1].at("role") == "DedicatedServer");
    CHECK(j["worlds"][1].at("hasAuthority") == true);
    CHECK(j["worlds"][1].at("entities") == 3);
    CHECK(j["worlds"][1].at("fixedUpdateSystems") == 3);

    // Absence must be absence, exactly as for capture/compare/settle: "this host
    // does not report worlds" and "this run had none" must not collapse into an
    // empty array an agent would read as a fact.
    Arcane::VerifyReport silent;
    silent.SetRun("dx12", 60, "frames-complete");
    CHECK_FALSE(nlohmann::json::parse(silent.ToJson()).contains("worlds"));
}

// ---- F4 plan 1 T12: schemaVersion 7 -- `viewMode` ----

TEST_CASE("schema 7: viewMode carries the editor camera's resolved mode, absent when never set", "[host][verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("D3D12", 60, "frames-complete");
    r.SetViewMode("perspective");
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == 15);
    REQUIRE(j.contains("viewMode"));
    CHECK(j.at("viewMode") == "perspective");

    // Absence must be absence: the runtime host has no editor camera and never
    // calls SetViewMode, so its report must not carry a mode a consumer could
    // mistake for a fact -- the same contract capture/compare/settle/worlds keep.
    Arcane::VerifyReport silent;
    silent.SetRun("Vulkan", 60, "frames-complete");
    CHECK_FALSE(nlohmann::json::parse(silent.ToJson()).contains("viewMode"));
}

// ---- Injected-overlay detection: schemaVersion 10 -- `foreignModules` ----

TEST_CASE("schema 10: foreignModules carries the process's matched overlay modules with product and tier",
          "[host][verify]")
{
    // The fact a red lane on a desk with an overlay is attributed by: which
    // injected modules the host found, which product each is, and whether it
    // is a Tier 1 (proven to corrupt the host) or a Tier 2 (present-path
    // hook, attribution only) one. The host hands the matches over; the
    // report computes nothing itself -- AddCensus's own rule.
    Arcane::VerifyReport r;
    r.SetRun("D3D12", 900, "frames-complete");
    std::vector<Arcane::ForeignModules::Match> found(3);
    found[0].module      = "GTIII-OSD64.dll";
    found[0].path        = "C:\\Program Files\\ASUS\\GPU TweakIII\\GTIII-OSD64.dll";
    found[0].product     = "ASUS GPU Tweak III on-screen display";
    found[0].tier        = 1;
    found[0].consequence = "releases the device too often";
    found[0].remedy      = "blacklist the host in its OSD settings";
    found[1].module      = "nvspcap64.dll";
    found[1].path        = "C:\\Program Files\\NVIDIA Corporation\\NVIDIA app\\nvspcap64.dll";
    found[1].product     = "NVIDIA ShadowPlay overlay";
    found[1].tier        = 2;
    // Uncatalogued: the path IS the attribution, there is no product to name.
    found[2].module      = "SomeNewOverlay64.dll";
    found[2].path        = "C:\\Program Files\\Vendor\\Overlay\\SomeNewOverlay64.dll";
    found[2].tier        = Arcane::ForeignModules::kTierUncatalogued;
    r.SetForeignModules(found);

    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == 15);
    REQUIRE(j.contains("foreignModules"));
    REQUIRE(j["foreignModules"].is_array());
    REQUIRE(j["foreignModules"].size() == 3);
    CHECK(j["foreignModules"][0].at("module")  == "GTIII-OSD64.dll");
    CHECK(j["foreignModules"][0].at("path")    == "C:\\Program Files\\ASUS\\GPU TweakIII\\GTIII-OSD64.dll");
    CHECK(j["foreignModules"][0].at("product") == "ASUS GPU Tweak III on-screen display");
    CHECK(j["foreignModules"][0].at("tier")    == 1);
    CHECK(j["foreignModules"][1].at("module")  == "nvspcap64.dll");
    CHECK(j["foreignModules"][1].at("tier")    == 2);
    CHECK(j["foreignModules"][2].at("module")  == "SomeNewOverlay64.dll");
    CHECK(j["foreignModules"][2].at("path")    == "C:\\Program Files\\Vendor\\Overlay\\SomeNewOverlay64.dll");
    CHECK(j["foreignModules"][2].at("product") == "");
    CHECK(j["foreignModules"][2].at("tier")    == 3);
    // The consequence and remedy are the WARN line's text, not report facts:
    // an agent acts on module + tier, a human reads the log.
    CHECK_FALSE(j["foreignModules"][0].contains("remedy"));
    CHECK_FALSE(j["foreignModules"][0].contains("consequence"));
}

TEST_CASE("schema 10: a scanned-and-clean process emits an EMPTY foreignModules array; a never-scanned run emits none",
          "[host][verify]")
{
    // "We looked and found nothing" is a fact; "we never looked" is the
    // absence every optional section keeps. Both hosts scan, so a clean desk
    // reports `[]` and an agent can rely on the key being there.
    Arcane::VerifyReport clean;
    clean.SetRun("Vulkan", 60, "frames-complete");
    clean.SetForeignModules({});
    const auto j = nlohmann::json::parse(clean.ToJson());
    REQUIRE(j.contains("foreignModules"));
    CHECK(j["foreignModules"].is_array());
    CHECK(j["foreignModules"].empty());

    Arcane::VerifyReport silent;
    silent.SetRun("Vulkan", 60, "frames-complete");
    CHECK_FALSE(nlohmann::json::parse(silent.ToJson()).contains("foreignModules"));
}

// ---- Inspector ownership arc: schemaVersion 11 -- `inspector` ----
TEST_CASE("schema 11: inspector carries the source and breadcrumb the editor's Inspector resolved to, absent when never set", "[host][verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("dx12", 1, "frames-complete");
    r.SetInspector("Player.arcinput", "Player.arcinput > Player > Jump");
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == 15);
    REQUIRE(j.contains("inspector"));
    CHECK(j["inspector"].at("source") == "Player.arcinput");
    CHECK(j["inspector"].at("breadcrumb") == "Player.arcinput > Player > Jump");
    Arcane::VerifyReport silent;
    silent.SetRun("dx12", 1, "frames-complete");
    CHECK_FALSE(nlohmann::json::parse(silent.ToJson()).contains("inspector"));
}

// ---- Inspector filters: schemaVersion 12 -- `inspector.instances` ----
TEST_CASE("schema 12: inspector.instances carries each instance's id, exclusions and routed source, empty when none were given", "[host][verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("dx12", 1, "frames-complete");
    r.SetInspector("Assets", "Assets > uv_marker.png",
                   { { 0, { "assets" }, "Scene", "Scene > Player" },
                     { 1, { "scene", "input-actions", "material", "sprite", "mesh" }, "Assets", "Assets > uv_marker.png" },
                     { 2, {}, "", "" } });
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == 15);
    REQUIRE(j.contains("inspector"));
    CHECK(j["inspector"].at("source") == "Assets");
    REQUIRE(j["inspector"].contains("instances"));
    const auto& inst = j["inspector"]["instances"];
    REQUIRE(inst.is_array());
    REQUIRE(inst.size() == 3);
    CHECK(inst[0].at("id") == 0);
    CHECK(inst[0].at("excluded") == nlohmann::json::array({ "assets" }));
    CHECK(inst[0].at("source") == "Scene");
    CHECK(inst[0].at("breadcrumb") == "Scene > Player");   // what THAT instance shows (final fix W)
    CHECK(inst[1].at("id") == 1);
    CHECK(inst[1].at("excluded") == nlohmann::json::array({ "scene", "input-actions", "material", "sprite", "mesh" }));
    CHECK(inst[1].at("source") == "Assets");
    CHECK(inst[1].at("breadcrumb") == "Assets > uv_marker.png");
    CHECK(inst[2].at("id") == 2);
    CHECK(inst[2].at("excluded").is_array());
    CHECK(inst[2].at("excluded").empty());           // All
    CHECK(inst[2].at("source") == "");               // routed to nothing
    CHECK(inst[2].at("breadcrumb") == "");

    // The two-argument form still emits the key, as an empty array: `instances`
    // is present whenever SetInspector ran.
    Arcane::VerifyReport bare;
    bare.SetRun("dx12", 1, "frames-complete");
    bare.SetInspector("Scene", "Scene");
    const auto b = nlohmann::json::parse(bare.ToJson());
    REQUIRE(b["inspector"].contains("instances"));
    CHECK(b["inspector"]["instances"].is_array());
    CHECK(b["inspector"]["instances"].empty());
}

// ---- Node page + editor upgrades s3.2: schemaVersion 13 -- `documents` ----
TEST_CASE("schema 13: documents carries each preview document's guid, kind, name and status ids, absent when never set", "[host][verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("dx12", 1, "frames-complete");
    r.SetDocumentPreviews({
        { "7e5a0011-0011-4011-8011-000000000011", "mesh", "ReferenceCube", "ok", "ready", true },
        { "7e5a0010-0010-4010-8010-000000000010", "material", "ReferenceCubeMaterial", "not-compiled-here", "no-device", false },
    });
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == 15);
    REQUIRE(j.contains("documents"));
    const auto& d = j["documents"];
    REQUIRE(d.is_array());
    REQUIRE(d.size() == 2);
    CHECK(d[0].at("guid") == "7e5a0011-0011-4011-8011-000000000011");
    CHECK(d[0].at("kind") == "mesh");
    CHECK(d[0].at("name") == "ReferenceCube");
    CHECK(d[0].at("compile") == "ok");
    CHECK(d[0].at("preview") == "ready");
    CHECK(d[0].at("image") == true);
    CHECK(d[1].at("kind") == "material");
    CHECK(d[1].at("compile") == "not-compiled-here");
    CHECK(d[1].at("preview") == "no-device");
    CHECK(d[1].at("image") == false);

    Arcane::VerifyReport silent;            // the runtime host never sets it
    silent.SetRun("dx12", 1, "frames-complete");
    CHECK_FALSE(nlohmann::json::parse(silent.ToJson()).contains("documents"));

    Arcane::VerifyReport none;              // set, but no document open: an empty array
    none.SetRun("dx12", 1, "frames-complete");
    none.SetDocumentPreviews({});
    const auto n = nlohmann::json::parse(none.ToJson());
    REQUIRE(n.contains("documents"));
    CHECK(n["documents"].empty());
}

// ---- Settings arc S6-GATE: schemaVersion 14 -- `cvarSets` ----
TEST_CASE("schema 14: cvarSets echoes each --set name with the PUBLISHED value, null for an unknown name, absent when never set", "[host][verify]")
{
    Arcane::CVarRegistry& reg = Arcane::CVarRegistry::Get();
    struct Unregister
    {
        ~Unregister() { Arcane::CVarRegistry::Get().UnregisterModule("s6gate-report-test"); Arcane::CVarRegistry::Get().PublishImmediate(); }
    } unregister;
    const Arcane::CVarHandle h = reg.Register(Arcane::CVarDesc{ "s6gatereport.count", Arcane::CVarType::Int32,
        Arcane::CVarValue::Int32(1), {}, {}, Arcane::CVarFlags::None, "test cvar", "s6gate-report-test" });
    REQUIRE_FALSE(h.IsStale());
    // What --set did at boot: the CommandLine rung, published.
    REQUIRE(reg.Set(h, Arcane::CVarValue::Int32(7), Arcane::SetBy::CommandLine, "", Arcane::CVarContext::Editor)
            == Arcane::SetResult::Applied);
    reg.PublishImmediate();

    Arcane::VerifyReport r;
    r.SetRun("dx12", 1, "frames-complete");
    r.SetCVarSets(Arcane::VerifyReport::EchoCVarSets({ "s6gatereport.count=7", "s6gatereport.missing=1", "no-equals-sign" }));
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == 15);
    REQUIRE(j.contains("cvarSets"));
    REQUIRE(j["cvarSets"].size() == 2);   // the malformed item is skipped
    CHECK(j["cvarSets"][0].at("name") == "s6gatereport.count");
    CHECK(j["cvarSets"][0].at("value") == "7");
    CHECK(j["cvarSets"][1].at("name") == "s6gatereport.missing");
    CHECK(j["cvarSets"][1].at("value").is_null());

    Arcane::VerifyReport none;
    none.SetRun("dx12", 1, "frames-complete");
    none.SetCVarSets({});
    CHECK(nlohmann::json::parse(none.ToJson()).at("cvarSets").empty());
    Arcane::VerifyReport silent;
    silent.SetRun("dx12", 1, "frames-complete");
    CHECK_FALSE(nlohmann::json::parse(silent.ToJson()).contains("cvarSets"));

    reg.ClearRung(h, Arcane::SetBy::CommandLine);
}

// ---- Text editor TE2-21: the schemaVersion that added `textDocuments` ----
TEST_CASE("verify report: textDocuments carries each open text document's facts; absent when never set", "[host][verify]")
{
    Arcane::VerifyReport r;
    r.SetRun("dx12", 1, "frames-complete");
    r.SetTextDocuments({ { "C:/p/Verify/Text/witness-sample.md", "witness-sample.md", "utf-8", "lf", 11, 2, 0, 0, false, false } });
    const auto j = nlohmann::json::parse(r.ToJson());
    REQUIRE(j["schemaVersion"].get<int>() == Arcane::VerifyReport::kSchemaVersion);
    CHECK(Arcane::VerifyReport::IsSupportedSchemaVersion(Arcane::VerifyReport::kSchemaVersion - 1));   // the previous schema stays readable
    REQUIRE(j.contains("textDocuments"));
    const auto& d = j["textDocuments"];
    REQUIRE(d.size() == 1);
    CHECK(d[0].at("path") == "C:/p/Verify/Text/witness-sample.md");
    CHECK(d[0].at("name") == "witness-sample.md");
    CHECK(d[0].at("encoding") == "utf-8");
    CHECK(d[0].at("eol") == "lf");
    CHECK(d[0].at("lines") == 11);
    CHECK(d[0].at("caretRow") == 2);
    CHECK(d[0].at("caretCol") == 0);
    CHECK(d[0].at("firstVisibleRow") == 0);
    CHECK(d[0].at("dirty") == false);
    CHECK(d[0].at("readOnly") == false);

    Arcane::VerifyReport none;
    none.SetRun("dx12", 1, "frames-complete");
    CHECK_FALSE(nlohmann::json::parse(none.ToJson()).contains("textDocuments"));
}
