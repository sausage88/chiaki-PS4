# chiakiPs4

chiaki-ng Remote Play client for PS4 (OpenOrbis, GoldHEN). Status and plan: `ROADMAP.md` (start there).

- `third_party/chiaki-ng` is a clean submodule: never edit it. Changes to chiaki-lib files live in `patches/`
  or in `src/` overrides of the same path, laid over at build time.
- Build environment and console: same as `../SourceEngine` (see its `CLAUDE.md`), `make` / `make upload` /
  `make fetch-log`.
- One PKG per rung: bump `VERSION` in the Makefile. Commit only after the console log verifies a rung
  (`chiakiPs4 XX.YY verified: …`).
