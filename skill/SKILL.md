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
- Imports follow `beee`: `herd "http"`, `herd "cave"`, `herd "crypto"`, `herd "json"`, or `herd "./local.mg"`.
- Comments: `// ...` and `/* ... */`. No semicolons. Strings: `"..."`, `'...'`, or multiline `"""..."""`. Newlines allowed inside `(...)` and `[...]`.
- Types: `int`, `float`, `text`, `bool`, `[T]` (lists), `map(T)` (`text -> T`), `stone Name { f: T }`.
- Variables infer type on first assignment (`x = 10`) and reject mismatched reassignment.
- Operators: `+ - * / %`, `== != < <= > >=`, `and or not`, unary `-`.
- Control flow:
  - `if cond { ... } else if cond2 { ... } else { ... }`
  - `while cond { ... }`
  - `for i in a..b { ... }` (half-open `[a, b)`) and `for x in xs { ... }`
  - `break`, `continue`, `return [val]`
- Functions:
  - `fn add(a: int, b: int) -> int { return a + b }` (shared C99 + JS)
  - `peak save(body: text) -> [Note] { ... }` (threaded server C route `/_mg/save`, returns primitives, `stone`, `[T]`, `[Stone]`)
  - `valley page() { ... }` (browser JS; calls to `peak` auto-fetch)
  - Custom `GET` route: `beee.route("/rss.xml", rss_fn, ctype="application/xml; charset=utf-8")`
  - Launch server: `beee.app(page, port=7192, title="...", css="/style.css", static="./public", head="...")`

## Built-ins (Standard / Goat Alias)
- Output & Stdin: `print(...)` / `bleat(...)`, `input([prompt])` / `sniff([prompt])`
- Files: `read_file(p)` / `graze(p)`, `write_file(p, s)` / `carve(p, s)`, `append_file(p, s)` / `stack(p, s)`
- Lists: `[a, b]`, `list(T)`, `list_int()`, `list_float()`, `list_text()`, `list_bool()`, `push(xs, v)` / `hoof(xs, v)`, `sort(xs)` / `ridge(xs)`, `len(x)`, `xs[i]`
- Maps (`text -> T`): `map(T)`, `map_int()`, `map_float()`, `map_text()`, `map_bool()`, `m[k]`, `m[k] = v`, `has(m, k)`, `del(m, k)`, `keys(m)`, `len(m)`
- Text, Time, Env & Base (2..36): `s[i]`, `len(s)`, `str(x)`, `int(x)`, `split(s, sep)`, `contains(s, sub)`, `replace(s, old, new[, count])`, `trim(s)`, `lower(s)`, `upper(s)`, `starts_with(s, p)`, `ends_with(s, suf)`, `index_of(s, sub)`, `slice(s, a, b)`, `html_esc(s)`, `now()`, `env(k[, def])`, `to_base(n, b)`, `from_base(s, b)`, `convert_base(s, fb, tb)`, `count_char(s, sub)`
- Browser (`valley` only): `show(...)`, `html(s)`, `dom_val(id)`, `dom_set(id, v)`, `dom_html(id, h)`, `store_get(k)`, `store_set(k, v)`, `url_path()`, `query_param(k)`, `go(path)`, `on(id, ev, fn)`
- Server request (`peak` / `beee.route`): `req_path()`, `req_query(k)`, `req_header(k)`, `req_cookie(k)`
- HTTP (`herd "http"`): `http.get(url[, hdr])`, `http.post(url, body[, hdr])`
- SQL (`herd "cave"`): `cave.exec(db, sql)`, `cave.query(db, sql)` -> `[text]`, `cave.one(db, sql)`, `cave.esc(s)`
- Crypto (`herd "crypto"`): `crypto.sha256(s)`, `crypto.rand_hex(n)`, `crypto.hash_pass(p)`, `crypto.verify_pass(p, stored)`
- JSON (`herd "json"`): `json.get(raw, path)`, `json.int(raw, path)`, `json.float(raw, path)`, `json.bool(raw, path)`, `json.len(raw, path)`, `json.has(raw, path)`
