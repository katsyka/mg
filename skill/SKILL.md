---
name: mg
description: Write, check, and run Mountain Goat (.mg) programs — a compact C99-compiled language for scripts, full-stack web apps, and AI agents.
---

# Mountain Goat (`.mg`) Reference

## CLI
- Run: `mg <file.mg>` (or `mg run <file.mg>`)
- Fast type-check (no gcc): `mg check --llm <file.mg>` (1-line errors)
- Read signatures only (~20 tokens): `mg outline <file.mg>`
- Build binary: `mg build <file.mg> -o <out>`
- Inspect C99: `mg --emit-c <file.mg>`

## Agent Workflow
1. Read `mg outline <file.mg>` before opening large `.mg` files.
2. Verify edits with `mg check --llm <file.mg>`.

## Core Rules
- Line 1 MUST be `beee "project-name"`.
- Imports follow `beee`: `herd "http"` or `herd "./local.mg"`.
- Comments: `// ...`. No semicolons.
- Types: `int`, `float`, `text`, `bool`, `[T]` (lists), `stone Name { f: T }`.
- Variables infer type on first assignment (`x = 10`) and reject mismatched reassignment.
- Operators: `+ - * / %`, `== != < <= > >=`, `and or not`, unary `-`.
- Control flow:
  - `if cond { ... } else if cond2 { ... } else { ... }`
  - `while cond { ... }`
  - `for i in a..b { ... }` (half-open `[a, b)`) and `for x in xs { ... }`
  - `break`, `continue`, `return [val]`
- Functions:
  - `fn add(a: int, b: int) -> int { return a + b }` (shared)
  - `peak save(body: text) -> Note { ... }` (server C route `/_mg/save`)
  - `valley page() { ... }` (browser JS; calls to `peak` auto-fetch)
  - Launch server: `beee.app(page, port=7192)`

## Built-ins (Standard / Goat Alias)
- Output: `print(...)` / `bleat(...)`
- Stdin: `input([prompt])` / `sniff([prompt])`
- Files: `read_file(path)` / `graze(path)`, `write_file(path, data)` / `carve(path, data)`, `append_file(path, data)` / `stack(path, data)`
- Lists: `[a, b]`, `list_int()`, `list_float()`, `list_text()`, `list_bool()`, `push(xs, v)` / `hoof(xs, v)`, `sort(xs)` / `ridge(xs)`, `len(x)`, `xs[i]`
- Text & Base (2..36): `s[i]`, `len(s)`, `str(x)`, `int(x)`, `split(s, sep)`, `contains(s, sub)`, `replace(s, old, new[, count])`, `to_base(n, b)`, `from_base(s, b)`, `convert_base(s, fb, tb)`, `count_char(s, sub)`
- Browser (`valley` only): `show(...)`, `html(s)`, `dom_val(id)`, `dom_set(id, v)`, `dom_html(id, h)`, `store_get(k)`, `store_set(k, v)`
- HTTP (`herd "http"`): `http.get(url)`, `http.post(url, body)`
- SQL (`herd "cave"`): `cave.exec(db, sql)`, `cave.query(db, sql)` -> `[text]`, `cave.one(db, sql)`, `cave.esc(s)`
