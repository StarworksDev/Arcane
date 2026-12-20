# Third-Party Notices

Arcane vendors its dependencies under `ThirdParty/`. Each dependency retains
its upstream license; where the vendored copy carries a license file, that
file is authoritative. Summary:

| Component | Path | License |
|---|---|---|
| Agility SDK (D3D12 redistributable) | `ThirdParty/AgilitySDK` | Microsoft Software License Terms, **not** MIT/permissive (`LICENSE.txt`) |
| Astra (ECS) | `ThirdParty/Astra` | MIT (`ThirdParty/Astra/LICENSE`) |
| bc7enc_rdo | `ThirdParty/bc7enc_rdo` | MIT or public domain, dual-licensed (`LICENSE`) |
| Catch2 | `ThirdParty/Catch2` | Boost Software License 1.0 (`LICENSE.txt`) |
| cgltf | `ThirdParty/cgltf` | MIT (`LICENSE`) |
| D3D12MemoryAllocator (D3D12MA) | `ThirdParty/D3D12MA` | MIT (`LICENSE`) |
| DirectX-Headers | `ThirdParty/DirectX-Headers` | MIT (`LICENSE`) |
| enkiTS | `ThirdParty/enkiTS` | zlib (`LICENSE`) |
| FreeType | `ThirdParty/freetype` | FreeType License (`LICENSE`) |
| glm | `ThirdParty/glm` | MIT / Happy Bunny (`LICENSE`) |
| Dear ImGui | `ThirdParty/imgui` | MIT |
| imgui-node-editor | `ThirdParty/imgui-node-editor` | MIT |
| Manifold2D (2D physics) | `ThirdParty/Manifold2D` | MIT (`ThirdParty/Manifold2D/LICENSE`) |
| meshoptimizer | `ThirdParty/meshoptimizer` | MIT (`LICENSE.md`) |
| miniaudio | `ThirdParty/miniaudio` | MIT-0 / public domain (`LICENSE`) |
| Mosaic | `ThirdParty/Mosaic` | MIT (`ThirdParty/Mosaic/LICENSE`) |
| msdfgen | `ThirdParty/msdfgen` | MIT (`LICENSE.txt`) |
| nlohmann/json | `ThirdParty/nlohmann` | MIT |
| NRI (NVIDIA Render Interface) | `ThirdParty/NRI` | MIT (`LICENSE.txt`) |
| PCRE2 | `ThirdParty/pcre2` | BSD-3-Clause WITH PCRE2-exception (`LICENCE.md`); JIT (sljit) BSD-2-Clause (`deps/sljit/LICENSE`) |
| PicoSHA2 | `ThirdParty/picosha2` | MIT |
| premake5 (binary) | `ThirdParty/premake5` | BSD 3-Clause |
| rapidcheck | `ThirdParty/rapidcheck` | BSD 2-Clause (`LICENSE.md`) |
| spdlog | `ThirdParty/spdlog` | MIT (`LICENSE`) |
| stb | `ThirdParty/stb` | MIT / Unlicense (`LICENSE`) |
| Tracy | `ThirdParty/tracy` | BSD 3-Clause (`LICENSE`; bundled libbacktrace: BSD) |
| VulkanMemoryAllocator (VMA) | `ThirdParty/VMA` | MIT (`LICENSE`) |
| Vulkan-Headers | `ThirdParty/Vulkan-Headers` | Apache-2.0 / MIT (`LICENSE`) |
| DXC (binaries) | `ThirdParty/tools/dxc` | LLVM / MIT / Microsoft (`LICENSE-*.txt`) |
| ShaderMake (binary) | `ThirdParty/tools/ShaderMake` | see `LICENSE` |

Build-time (not vendored):

- **SDL3** is installed via vcpkg (`scripts/setup-vcpkg-deps.bat`) as
  `SDL3.dll`, staged beside each program -- zlib license.

Reimplemented (not vendored):

- **Playwright's image comparator** -- `Source/Runtime/ArcaneAssets/src/Arcane/Assets/ImageCompare.*`
  is a C++ reimplementation of `packages/utils/image_tools/*` and
  `packages/utils/comparators.ts` from microsoft/playwright, Apache License 2.0,
  Copyright (c) Microsoft Corporation. Constants and cascade structure are adopted
  verbatim. Their test fixtures are vendored under `ThirdParty/playwright-fixtures/`
  and used as a conformance corpus.
- **Zed's `sum_tree`** -- `Source/Editor/ArcaneText/src/Arcane/Text/Core/Rope.*` is a concrete
  B+ tree rope whose design (per-node cached summaries, seeking on one dimension
  while accumulating another, persistent path-copying nodes) is informed by
  `crates/sum_tree` from zed-industries/zed, Apache License 2.0, Copyright
  Zed Industries, Inc. No code was ported; the attribution is a courtesy
  (text-editor spec s3.1, s10). Zed's GPL crates were design reference only.

Ported grammar content (not vendored):

- **lite-xl** (https://github.com/lite-xl/lite-xl), MIT License, Copyright (c) 2020 rxi,
  Copyright (c) 2020-2022 Francesco Abbate, Copyright (c) 2022-present Lite XL Team --
  these `data/Syntaxes/` grammars translate the rules of lite-xl's `data/plugins/language_*.lua`
  into the `.arcsyntax` format: `Lua.arcsyntax` (`language_lua.lua`), `Markdown.arcsyntax`
  (`language_md.lua`), `C.arcsyntax` (`language_c.lua`), `CPP.arcsyntax` (`language_cpp.lua`),
  `Python.arcsyntax` (`language_python.lua`), `JavaScript.arcsyntax` (`language_js.lua`),
  `CSS.arcsyntax` (`language_css.lua`), `HTML.arcsyntax` (`language_html.lua`), and
  `TypeScript.arcsyntax`, which repeats `JavaScript.arcsyntax`'s rules (`language_js.lua`) beside
  its own original TypeScript rules. Each file's `"notice"` field names the source; the full licence
  text ships beside it as `data/Syntaxes/NOTICE-lite-xl.txt`.

Fonts shipped under `data/font/`:

- **Inter** -- SIL Open Font License 1.1 (`data/font/inter/OFL.txt`)
- **Roboto** -- SIL Open Font License 1.1 (`data/font/roboto/OFL.txt`)
- **Lucide** (icon font) -- ISC license (lucide.dev)
- **Aldo the Apache** (`data/font/aldotheapache`) -- freeware display font by
  AJ Paglia; distributed as free for personal and commercial use with
  modification and redistribution permitted (per its distribution listings,
  e.g. dafont/blogfonts, verified 2026-08-11). No formal license text ships
  with the font upstream.
