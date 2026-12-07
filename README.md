# rigColibri

Local [colibri](https://github.com/JustVugg/colibri) chat inside a RigKit app. The panel talks to a `coli serve` on loopback. Turns spend RAM and time on this machine - not API tokens.

## Why this pack

Colibri is a separate C engine + Python gateway. This pack never compiles those engines. `rigcolibri_deploy(<target>)` copies a pinned release archive (and on Windows, embeddable CPython) into `<exeDir>/data/colibri/runtime`. Models download into a **shared** folder (`%LOCALAPPDATA%/RigKit/colibri/models` on Windows; override in Preferences or `RIGCOLIBRI_MODELS_DIR`) so every RigKit app on the machine reuses one copy. Sizes are large - the panel asks before downloading.

Colibri also registers a `colibri` backend on **rigLlm** (the shared chat, tool loop and OpenAI client live there; this pack keeps install, catalog, download and serving). Add **rigLlm** to the app (`packs->registerPack<rigkit::rigLlm>()` before **rigColibri**) so other LLM panels can chat with it too.

In-app file tasks use **rigAcp** `CodeBridge` (`read_text_file` / `write_text_file`). Writes wait for Allow. **rigAgentty** stays the cloud-agent panel.

## Usage

1. Depend on **rigColibri** (pulls **rigAcp** + **rigImGui**).
2. Call `rigcolibri_deploy(yourTarget)` from the app `CMakeLists.txt`.
3. Register after UI:

```cpp
rigkit::rigColibri::Options opts;
opts.windowVisible = true;
opts.workspace = AppPaths::getUserDataDir();
packs->registerPack(std::make_shared<rigkit::rigColibri>(opts));
```

4. Open **Colibri** (View menu), list models, download one that fits, chat.
5. While chatting: **Change model...** stops the engine and shows installed models; **Download more...** opens the catalog (optional: show models that may not fit). Switching reloads the engine.

## Preferences

**File > Preferences > rigColibri**

| Field | Purpose |
|-------|---------|
| Workspace | Tool jail root (empty = user data dir) |
| Models Dir | Shared model folder (empty / default = OS RigKit share) |
| Fixed Port | Loopback port for coli (0 = claim a free port) |
| Max Tokens | Cap each reply (default 512; coli otherwise asks for the whole context) |
| Context Tokens | Engine CTX at setup/start (default 4096; lower frees VRAM for experts) |
| GPU Devices | Coli `--gpu`: empty = leave setup default; `none` = CPU; `0` = one card; `0,1` = dual Vulkan / multi CUDA. Written into `setup.json` before every start |
| Backend | Coli setup `--backend`: empty/`auto`, `cpu`, `vulkan`, or `cuda`. Arm64 always forces `cpu` |

After changing Context Tokens, GPU Devices, or Backend, **Start** the model again so setup rewrites `setup.json`. Speed is mostly the local engine (tok/s), not the panel.

### Multi-GPU

Coli does not take `--gpu` on `start`; the pack patches `COLI_SETUP_HOME/setup.json` (`args` + `env`) before start:

- Vulkan: at most two devices (`0,1` sets `COLI_VK_DEV` / `COLI_VK_DEV2`)
- CUDA: `0,1,2,...` via `--gpu` / `COLI_GPUS` (expert tier budget across cards)

Status line reports the **actual** backend coli loaded (CPU / vulkan / cuda + device name when present).

## Pi / rebuild

Opt-in author tool. Floor board is **Pi 5 + AI HAT+ 2** ([pi-host.md](../../docs/contract/pi-host.md), [ai-lanes.md](../../docs/contract/ai-lanes.md)).

- **Colibri on Pi:** aarch64 archive is CPU-only. Prefs default to Backend `cpu`, GPU Devices `none`, lower ctx/max tokens. Catalog "small" MoE still wants several GB of RAM (`inkling2-mini-iq2` is the lightest fit at ~4 GB min) - keep this pack **off** lean show installs. **Pi risk.** Hailo does **not** accelerate Colibri GGUF.
- **Pi LLM on AI HAT+ 2:** use Hailo Gen-AI Model Zoo via `hailo-ollama` (planned **rigHailoGenAI**), not this pack. Launch models that fit the 8 GB on-board RAM, e.g. `llama3.2:1b`, `qwen2:1.5b`, `qwen2.5-instruct:1.5b`, `qwen2.5-coder:1.5b`, `deepseek_r1_distill_qwen:1.5b`. Original AI HAT+ (8/8L) has no LLM lane.

**Rebuild risk:** archive is copied, never compiled here.

## Hero

- [`examples/example-colibri`](examples/example-colibri/) - Colibri dock + seeded `sample.py` under user data.
- [`examples/example-rigworks`](examples/example-rigworks/) - Colibri grounded in RigWorks with live entity-creation tools and `.rig` export.

## Style

Format first-party `src/` and `examples/` with clang-format before commit (never `third_party/`).

```bash
./tools/format.sh
./tools/install-hooks.sh
```

[API/docs](https://rigkid.github.io/rigColibri/)
