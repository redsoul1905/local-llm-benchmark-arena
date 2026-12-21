# Local LLM Benchmark Arena (5 Local Models × 7 Complex Coding/3D Prompts)

Interactive side-by-side 50/50 fullscreen comparison dashboard and double-blind 35/35 evaluation of 5 local LLMs running on a single **RTX 5080 (16 GB VRAM) + Ryzen 7 9800X3D**:

- **Live Interactive Arena:** https://redsoul1905.github.io/local-llm-benchmark-arena/

## Models Tested (Isolated Zero-Memory Hermes Sandboxes, MAX / xhigh Thinking)
1. **Mistral 5 Nano Preview MXFP4** (Basalt v0.10.0, 128K) — **88.6 / 100** (620/700, 4× #1, 7/7 Top-2)
2. **Qwen 4 35B A3B ExpQ8** (Basalt 0.7.1, 128K) — **70.4 / 100** (493/700, 1× #1, fastest at 135.2 t/s)
3. **Qwen 3.8 Flash Next Q8 / DQ8** (Basalt 0.5.5, 128K) — **62.6 / 100** (438/700, 2× #1)
4. **Qwen 3.8 Flash Next Q3 XXS** (Basalt 0.5.5, 128K) — **61.4 / 100** (430/700)
5. **Muse Glimmer 1.5 30B INT4 + DFlash-2** (llama.cpp, 64K) — **60.3 / 100** (422/700, lowest token spend at 1.56M)

## Charts
![Leaderboard](charts/01_overall_leaderboard.png)
![Heatmap](charts/02_prompt_heatmap.png)
![Efficiency](charts/03_speed_efficiency_vs_quality.png)
