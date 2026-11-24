## 1. Naming: rust convention, no camel_case

- Functions, methods, variables, modules, files: `snake_case`.
- Types, structs, enums, traits/classes: `PascalCase`.
- Constants, statics: `SCREAMING_SNAKE_CASE`.
- Never use `camelCase` (e.g. not `createBuffer`/`acquireCmd`, but
  `create_buffer`/`acquire_cmd`). This applies to C++ code, docs code blocks,
  and new file names.
- `src/` was renamed to C++ idiom (`Board(int)` constructor, `snake_case`
  throughout). No grandfathered names remain; the rule applies everywhere.

## 2. Present by block/intention, not every line

- Before any edit: read the full target file/section.
- Present changes scoped to each block/intention, e.g.: changed file
  `docs/rhi-design.md` lines x-y to update `abc`, plus call sites `xyz` to
  follow, plus the def supporting the change. Line ranges + what/why per block.
- Full line-by-line diff only on request, or for tricky logic changes.
  Mechanical renames (e.g. `camelCase` → `snake_case`) use block summaries.
- Never hide edits, never batch unrelated intentions, never commit/push.
- Code blocks in chat must be complete and copy-pasteable, not sketches with
  `...` unless the user explicitly allows elision.

## 3. Never guess, never act before confirmation

- If intent is ambiguous, stop and ask via question tool. Do not pick a default
  and proceed.
- No file writes, no shell commands with side effects, no plan changes without
  an explicit user `ok`/`yes` for that specific action.
- Corrections and scope constraints persist across turns until the user lifts
  them. When in doubt, obey the tighter constraint and ask.
