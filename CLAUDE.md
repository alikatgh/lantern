# Lantern 1.2 & Wick 0.7 — AI Coding Agent Guide (CLAUDE.md / AGENTS.md)

This repository (`alikatgh/lantern`, zlib license) is the **open-source 3DS-class 3D engine, Wick 0.7 programming language, and Famemu Developer SDK**.

## Instant Context for Claude Code, Codex, Cursor & Antigravity
1. **Read `llms.txt`** in the repo root (live mirror: `https://play.famemu.aulenor.com/llms.txt`) for the Wick 0.7 syntax and Lantern 1.2 `lt.*` API reference.
2. **Read `docs/3DS_CRAFT_GUIDE.md`** for the 9 rules of Nintendo 3DS-class visual polish (real hand-painted `.webp` textures + auto-generated Normal Maps, `1024×1024` PCF soft shadows, 36° oblique camera, warm-sun/cool-bounce hemisphere lighting, ACES filmic grading, sculpted props, illustrated HUD).
3. **Installable Agent Skill:** Copy `skills/famemu-game-dev/SKILL.md` into your agent's skills directory for turnkey multi-platform game creation.

## End-to-End Developer & AI Agent Loop
```bash
# Scaffold a multi-file 3DS-Zelda starter project
node tools/famemu-cli/famemu.mjs init games/my_quest

# Verify compilation + 120 simulated gameplay frames headlessly in real WASM (zero browser!)
node tools/famemu-cli/famemu.mjs check games/my_quest

# Pack CRC-32 LANTPKG1 .lant cartridge
node tools/famemu-cli/famemu.mjs pack games/my_quest

# Generate a local manifest for creator review
node tools/famemu-cli/famemu.mjs plan games/my_quest --json
```

Follow section 5 of `llms.txt`. Stop at review. Never give the editing agent a publisher credential.

## Flagship reference

Study `games/vale_of_embers/main.wick` for camera motion, combat and shrine progression.
