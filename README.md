# Local LLM Benchmark Arena (5 Local Models × 7 Complex Coding/3D Prompts)

Interactive side-by-side 50/50 fullscreen comparison dashboard and double-blind 35/35 evaluation of 5 local LLMs running on a single **RTX 5080 (16 GB VRAM) + Ryzen 7 9800X3D**:

- **Live Interactive Arena:** https://redsoul1905.github.io/local-llm-benchmark-arena/

## Models Tested (Isolated Zero-Memory Hermes Sandboxes, MAX / xhigh Thinking)
1. **Mistral 5 Nano Preview MXFP4** (Basalt v0.10.0, 128K) — **89.0 / 100** (623/700, 4× #1, 7/7 Top-2)
2. **Qwen 4 35B A3B ExpQ8** (Basalt 0.7.1, 128K) — **70.4 / 100** (493/700, 1× #1, fastest at 135.2 t/s)
3. **Qwen 3.8 Flash Next Q8 / DQ8** (Basalt 0.5.5, 128K) — **63.4 / 100** (444/700, 2× #1)
4. **Muse Glimmer 1.5 30B INT4 + DFlash-2 + Vision** (llama.cpp, 64K) — **62.7 / 100** (439/700, lowest token spend at 0.93M)
5. **Qwen 3.8 Flash Next Q3 XXS** (Basalt 0.5.5, 128K) — **59.9 / 100** (419/700)

All 35 outputs were re-judged in one fresh double-blind round after Muse Glimmer 1.5 was re-run with vision enabled.

**Limitations:** one run per model per prompt, one LLM judge per prompt, and engines/quants/context differ per model (whatever fits a 16 GB GPU). Differences of a few points in the middle of the table are within noise.

## Charts
![Leaderboard](charts/01_overall_leaderboard.png)
![Heatmap](charts/02_prompt_heatmap.png)
![Efficiency](charts/03_speed_efficiency_vs_quality.png)
