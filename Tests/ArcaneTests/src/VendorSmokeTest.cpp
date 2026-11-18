// Vendored-dependency smoke tests. One test case per ThirdParty dep proving
// it compiles, links, and does one real operation headlessly (no window,
// no GPU, no audio device). Grown task-by-task during M0; the Playground
// (M3) is the *integration* test -- these are arrival gates.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

// ---------------------------------------------------------------- glm
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

TEST_CASE("glm: vector and matrix math", "[vendor][glm]")
{
    glm::vec3 a(1.0f, 0.0f, 0.0f);
    glm::vec3 b(0.0f, 1.0f, 0.0f);
    REQUIRE(glm::dot(a, b) == 0.0f);
    REQUIRE(glm::cross(a, b) == glm::vec3(0.0f, 0.0f, 1.0f));
}

// ---------------------------------------------------------------- stb
// F2b Task 3: stb's IMPLEMENTATION TU moved to Source/Developer/ArcaneAssetPipeline/src/Arcane/AssetPipeline/
// StbImpl.cpp (TextureImporter.cpp needs stbi_load_from_memory), and that static lib is linked
// into this exe (see premake5.lua's ArcaneTests `links`). Defining the IMPLEMENTATION macros
// here too would merge a SECOND copy of every stb symbol into this exe and fail to link
// (LNK2005) -- declarations only; this test still exercises the real write->read round trip,
// just against the symbols ArcaneAssetPipeline's TU provides.
#include <stb_image.h>
#include <stb_image_write.h>

#include <cstring>
#include <vector>

namespace {
    void CollectPng(void* ctx, void* data, int size)
    {
        auto* out = static_cast<std::vector<unsigned char>*>(ctx);
        out->insert(out->end(), static_cast<unsigned char*>(data),
                    static_cast<unsigned char*>(data) + size);
    }
}

TEST_CASE("stb: PNG write -> read round-trip in memory", "[vendor][stb]")
{
    const unsigned char pixels[2 * 2 * 4] = {
        255, 0, 0, 255,   0, 255, 0, 255,
        0, 0, 255, 255,   255, 255, 255, 255,
    };
    std::vector<unsigned char> png;
    REQUIRE(stbi_write_png_to_func(&CollectPng, &png, 2, 2, 4, pixels, 2 * 4) != 0);

    int w = 0, h = 0, comp = 0;
    unsigned char* decoded = stbi_load_from_memory(png.data(), (int)png.size(),
                                                   &w, &h, &comp, 4);
    REQUIRE(decoded != nullptr);
    REQUIRE(w == 2);
    REQUIRE(h == 2);
    REQUIRE(std::memcmp(decoded, pixels, sizeof(pixels)) == 0);
    stbi_image_free(decoded);
}

// ---------------------------------------------------------------- miniaudio
// Implementation TU lives in MiniaudioImpl.cpp to keep this file readable.
extern "C" const char* ma_version_string(void);

TEST_CASE("miniaudio: implementation links and reports a version", "[vendor][miniaudio]")
{
    const char* v = ma_version_string();
    REQUIRE(v != nullptr);
    REQUIRE(v[0] == '0'); // 0.11.x series
}

// ---------------------------------------------------------------- Astra
#include <Astra/Astra.hpp>

namespace {
    struct SmokePosition { float x, y, z; };
}

TEST_CASE("Astra: registry create/get round-trip", "[vendor][astra]")
{
    Astra::Registry registry;
    Astra::Entity e = registry.CreateEntityWith(SmokePosition{1.0f, 2.0f, 3.0f});

    SmokePosition* p = registry.GetComponent<SmokePosition>(e);
    REQUIRE(p != nullptr);
    REQUIRE(p->x == 1.0f);
    REQUIRE(p->z == 3.0f);
}

namespace
{
    struct SmokeSlot { int id = 0; };
    struct SmokeBag  { std::vector<SmokeSlot> slots; };
}
ASTRA_REFLECT_TYPE(SmokeSlot)
    ASTRA_REFLECT_FIELD(SmokeSlot, id)
ASTRA_END_REFLECT_TYPE()
ASTRA_REFLECT_TYPE(SmokeBag)
    ASTRA_REFLECT_FIELD(SmokeBag, slots)
ASTRA_END_REFLECT_TYPE()

TEST_CASE("Astra: FieldInfo carries std::vector element access (2026-09-11 vendor)", "[vendor][astra]")
{
    // The primitive the reflection->JSON container branch and the Inspector
    // list editor stand on. Pinned here so a future re-vendor that drops it
    // fails HERE, by name, not deep inside SceneJsonTest.
    const Astra::TypeMeta* meta = Astra::GetMeta<SmokeBag>();
    REQUIRE(meta != nullptr);
    REQUIRE(meta->fields.size() == 1);
    const Astra::FieldInfo& f = meta->fields[0];
    REQUIRE(f.isVector);
    CHECK(f.elementTypeHash == Astra::TypeID<SmokeSlot>::Hash());
    CHECK(f.elementSize == sizeof(SmokeSlot));
    SmokeBag bag;
    REQUIRE(static_cast<bool>(f.vectorResize));
    f.vectorResize(&bag, 3);
    CHECK(f.vectorSize(&bag) == 3);
    static_cast<SmokeSlot*>(f.vectorElement(&bag, 2))->id = 9;
    CHECK(bag.slots[2].id == 9);
}

// ---------------------------------------------------------------- enkiTS
#include <TaskScheduler.h>
#include <atomic>

TEST_CASE("enkiTS: parallel task set sums a range", "[vendor][enkits]")
{
    enki::TaskScheduler scheduler;
    scheduler.Initialize();

    std::atomic<uint32_t> count{0};
    enki::TaskSet task(10000, [&](enki::TaskSetPartition range, uint32_t) {
        count.fetch_add(range.end - range.start, std::memory_order_relaxed);
    });
    scheduler.AddTaskSetToPipe(&task);
    scheduler.WaitforTask(&task);

    REQUIRE(count.load() == 10000);
}

// ---------------------------------------------------------------- FreeType
#include <ft2build.h>
#include FT_FREETYPE_H

TEST_CASE("FreeType: library init/done and version", "[vendor][freetype]")
{
    FT_Library lib = nullptr;
    REQUIRE(FT_Init_FreeType(&lib) == 0);

    FT_Int maj = 0, min = 0, patch = 0;
    FT_Library_Version(lib, &maj, &min, &patch);
    REQUIRE(maj == 2);
    REQUIRE(min >= 13);

    REQUIRE(FT_Done_FreeType(lib) == 0);
}

// ---------------------------------------------------------------- cgltf
// F2c Task 1: cgltf's IMPLEMENTATION TU lives at Source/Developer/ArcaneAssetPipeline/src/Arcane/
// AssetPipeline/CgltfImpl.cpp (MeshImporter.cpp needs cgltf_parse/cgltf_validate),
// which EXPORTS the three entry points this test calls from ArcaneAssetPipeline.dll
// (P2). Declarations only -- a CGLTF_IMPLEMENTATION here would be a second copy.
#include <cgltf.h>

TEST_CASE("cgltf: a minimal glTF parses, validates, and reports its meshes",
          "[vendor][cgltf]")
{
    // The smallest legal glTF 2.0 document: asset block + one empty scene.
    static constexpr char kJson[] =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[]}],"scene":0})";

    cgltf_options options{};
    cgltf_data* data = nullptr;
    REQUIRE(cgltf_parse(&options, kJson, sizeof(kJson) - 1, &data) == cgltf_result_success);
    REQUIRE(data != nullptr);
    // MANDATORY on every import (spec s4.5, and the CVE the pin exists for) --
    // proven callable here so a vendoring slip that drops it is caught at arrival.
    CHECK(cgltf_validate(data) == cgltf_result_success);
    CHECK(data->meshes_count == 0);
    CHECK(data->scenes_count == 1);
    cgltf_free(data);
}

TEST_CASE("cgltf: a truncated document is refused, not crashed", "[vendor][cgltf]")
{
    static constexpr char kTruncated[] = R"({"asset":{"vers)";
    cgltf_options options{};
    cgltf_data* data = nullptr;
    CHECK(cgltf_parse(&options, kTruncated, sizeof(kTruncated) - 1, &data)
          != cgltf_result_success);
    if (data) cgltf_free(data);
}

// -------------------------------------------------------- meshoptimizer
#include <meshoptimizer.h>

TEST_CASE("meshoptimizer: remap deduplicates identical vertices", "[vendor][meshopt]")
{
    struct V { float x, y, z; };
    // Six positions, two of them exact duplicates of earlier ones.
    const V vertices[6] = {
        {0,0,0}, {1,0,0}, {0,1,0},
        {0,0,0}, {1,0,0}, {1,1,0},
    };
    const unsigned int indices[6] = { 0, 1, 2, 3, 4, 5 };

    std::vector<unsigned int> remap(6);
    const size_t unique = meshopt_generateVertexRemap(
        remap.data(), indices, 6, vertices, 6, sizeof(V));
    CHECK(unique == 4);   // {0,0,0}, {1,0,0}, {0,1,0}, {1,1,0}
}

TEST_CASE("meshoptimizer: vertex-cache optimization preserves the triangle set",
          "[vendor][meshopt]")
{
    unsigned int indices[6] = { 0, 1, 2, 2, 1, 3 };
    unsigned int optimized[6] = {};
    meshopt_optimizeVertexCache(optimized, indices, 6, 4);
    // Same triangles, possibly reordered -- the multiset of index values is invariant.
    std::vector<unsigned int> before(std::begin(indices), std::end(indices));
    std::vector<unsigned int> after(std::begin(optimized), std::end(optimized));
    std::sort(before.begin(), before.end());
    std::sort(after.begin(), after.end());
    CHECK(before == after);
}


// ---------------------------------------------------------------- PCRE2
// PCRE2 10.49 (text editor spec s4.2): the 8-bit library is built with
// Unicode and JIT; the editor compiles every pattern with PCRE2_UTF |
// PCRE2_MATCH_INVALID_UTF, so a subject holding a raw invalid byte matches
// instead of failing. JIT is available on every CI leg (x64 Windows, x86_64
// Linux, arm64 macOS).
#define PCRE2_STATIC
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <cstddef>
#include <cstdint>
#include <string>

TEST_CASE("PCRE2: the 8-bit library JIT-compiles and matches, invalid UTF tolerated", "[vendor][pcre2]")
{
    std::uint32_t jit = 0;
    REQUIRE(pcre2_config(PCRE2_CONFIG_JIT, &jit) >= 0);
    CHECK(jit == 1u);

    int errorCode = 0;
    PCRE2_SIZE errorOffset = 0;
    pcre2_code* code = pcre2_compile(reinterpret_cast<PCRE2_SPTR>("(\\d+)-(\\w+)"), PCRE2_ZERO_TERMINATED,
                                     PCRE2_UTF | PCRE2_MATCH_INVALID_UTF | PCRE2_UCP, &errorCode, &errorOffset, nullptr);
    REQUIRE(code != nullptr);
    REQUIRE(pcre2_jit_compile(code, PCRE2_JIT_COMPLETE) == 0);
    std::size_t jitSize = 0;
    REQUIRE(pcre2_pattern_info(code, PCRE2_INFO_JITSIZE, &jitSize) == 0);
    CHECK(jitSize > 0u);

    pcre2_match_data* md = pcre2_match_data_create(8, nullptr);
    REQUIRE(md != nullptr);
    const std::string subject = "id 42-abc";
    REQUIRE(pcre2_match(code, reinterpret_cast<PCRE2_SPTR>(subject.data()), subject.size(), 0, 0, md, nullptr) == 3);
    const PCRE2_SIZE* ov = pcre2_get_ovector_pointer(md);
    CHECK(ov[0] == 3u); CHECK(ov[1] == 9u);   // "42-abc"
    CHECK(ov[2] == 3u); CHECK(ov[3] == 5u);   // "42"
    CHECK(ov[4] == 6u); CHECK(ov[5] == 9u);   // "abc"

    const std::string invalid = std::string("x") + '\xE9' + "y 7-q";   // a lone Latin-1 byte
    REQUIRE(pcre2_match(code, reinterpret_cast<PCRE2_SPTR>(invalid.data()), invalid.size(), 0, 0, md, nullptr) == 3);
    CHECK(pcre2_get_ovector_pointer(md)[0] == 4u);

    pcre2_match_data_free(md);
    pcre2_code_free(code);
}
