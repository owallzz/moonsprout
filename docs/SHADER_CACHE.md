# Shipped shader list (`initial_pipeline_cache.db`)

Aurora creates every GPU pipeline the first time a draw needs it. Because draws wait for their
pipeline (`aurora_set_blocking_pipelines`, `port/launcher/video.cpp`), each new pipeline freezes the
frame for 30–230 ms (about 85 ms on average on a Windows/D3D12 test PC). The audio repeats its last
buffer during the freeze. With an empty cache, the title screen froze for 1.7 s and the start of a VS
match for 2.2 s.

## How it works

- Aurora keeps a per-player pipeline cache (`pipeline_cache.db` in the data folder). Each row is a
  pipeline *description* (shader type and GX/clear/RmlUI config) and the frame where it was first
  used. It holds no game data and no compiled code, so it is the same on every PC.
- At start-up Aurora merges `initial_pipeline_cache.db` into that cache if the file is next to the
  program (`SDL_GetBasePath()`; `Contents/Resources` in the macOS bundle). It then builds every known
  pipeline in the background, in first-use order.
- The pipelines are built on several worker threads (patch `0011-parallel-pipeline-workers`): half the
  CPU threads, at most 8. `AURORA_PIPELINE_THREADS=<n>` overrides the count (`1` is the old single
  worker). Dawn's `ImplicitDeviceSynchronization` is requested so the device is safe to use from them.
  On a Ryzen 9 7900X3D with an RTX 4070 SUPER (Linux, Vulkan) this took the warm-up with every cache
  empty from 27.1 s to 4.5 s, and with the driver cache warm from 1.2 s to 0.35 s.
- The start menu and the game do not wait for the warm-up: they draw while it runs, and the
  overlay's "Preparing N shaders" pill shows its progress. A draw whose pipeline is still queued
  builds it at once on the drawing thread instead of waiting behind the warm-up queue, and waits only
  if a worker already has it. On a cold cache the start menu now shows after 0.7 s instead of a
  5.3 s black screen; the live scene behind it can stall once for about 0.8 s while it loads during
  the warm-up. `MPPM_SHADER_WARMUP=1` restores the old wait (`wait_for_shader_warmup` in
  `port/main.cpp`), and headless harness runs never wait.
- The GPU driver's compiled code (Dawn's `dawn_cache.db`) depends on the graphics card and driver, so
  it can't be shipped. The first launch after an install or a driver update compiles everything once,
  behind the progress pill. Later launches rebuild quickly from the driver cache.

## Regenerating the file

The file lives at `packaging/shaders/initial_pipeline_cache.db`. The build copies it next to the
program, and the release scripts in `tools/release/` package it. Regenerate it after changes that add
new pipeline configurations (renderer, GX or Aurora updates, new effects):

1. Use a fresh, empty data folder (a portable build with `portable.txt`, or a copy of the program in
   a new folder), so that no rows come from an older build.
2. Play as much of the game as you can with that data folder: the title and attract demo, the story
   matrix (`tools/story/story_matrix.py`, docs/STORY_MATRIX.md), a VS match, Challenge Mode and the
   menus. Every run that uses the same data folder adds its pipelines.
3. Quit normally, so the cache writer flushes, and copy `<data>/pipeline_cache.db` to
   `packaging/shaders/initial_pipeline_cache.db`. Optionally run `sqlite3 <file> VACUUM` first.

An Aurora update that changes the cache schema (`PipelineCacheSchema`) makes Aurora ignore an old file
("does not use schema version" in the log). Regenerate the file when that happens.
