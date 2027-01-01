# Mountain Goat (`mg`)

![Mountain Goat](site/assets/goat-wide.jpg)

A small, statically typed systems and full-stack language that compiles directly to C99 (and browser JS for `valley` blocks). Built from scratch in C99 with zero LLVM, zero garbage collector, and first-class ergonomics for both human developers and AI coding agents.

## Why Mountain Goat

- **Direct C99 backend:** Emits readable C99 and compiles with `gcc -O2`—native binary speed without LLVM build times.
- **One-file full-stack:** Write `stone` data types, `peak` server functions, and `valley` browser UI in a single `.mg` file. Calls from `valley` to `peak` automatically generate the C HTTP/JSON endpoint and browser `fetch()` RPC.
- **Built for AI agents:** Low-token syntax, `mg outline` for signature-only file reads, and `mg check --llm` for compact single-line diagnostics.
- **Never slips silently:** Every token and AST node carries a `Span { start, len }`, producing exact `slipped in file:line:col` error messages with `Try:` hints.

## Quick Start

### Linux / macOS / WSL

```bash
git clone https://github.com/katsyka/mg.git
cd mg
make
sudo make install

mg examples/hello.mg
mg check --llm examples/core_demo.mg
mg outline examples/web_demo.mg
mg build examples/core_demo.mg -o app
```

### Windows

1. Install GCC once (if not installed): `winget install BrechtSanders.WinLibs.POSIX.UCRT` (and optionally `winget install SQLite.SQLite` for `herd "cave"`).
2. Build and add `mg.exe` to your User `PATH`:

```bat
git clone https://github.com/katsyka/mg.git
cd mg
powershell -ExecutionPolicy Bypass -File install.ps1
```

Reopen your terminal and run `mg examples\hello.mg`.

### VS Code Extension

Syntax highlighting (`.mg`), block/line comment toggling, and snippets:

```bat
irm https://mg.katsyka.dev/mg.vsix -OutFile mg.vsix; code --install-extension mg.vsix
```

(On Linux/macOS: `curl -sLO https://mg.katsyka.dev/mg.vsix && code --install-extension mg.vsix`.)

## Examples

### 1. Scripts, Arbitrary Base Conversion, and Goat Aliases

Every `.mg` file starts with `beee "project-name"`. Standard names and Mountain Goat aliases work interchangeably.

```text
beee "alpine"

xs = [30, 10]
hoof(xs, 20)        // or push(xs, 20)
ridge(xs)           // or sort(xs)
bleat(xs[0], xs[2]) // or print(...) -> 10 30

bleat(to_base(255, 16))             // FF
bleat(convert_base("77", 8, 2))     // 111111
bleat(count_char(to_base(26, 3), "2")) // 3
```

### 2. Full-Stack `peak` / `valley` / `beee.app`

```text
beee "web-demo"

stone Note {
    id: int
    body: text
}

peak save(body: text) -> Note {
    return Note { id: 1, body: body }
}

valley page() {
    html("<h1>Mountain Goat Web</h1>")
    n = save("climbed it")
    show("Saved:", n.id, n.body)
}

beee.app(page, port=7192)
```

`./mg examples/web_demo.mg` compiles a standalone POSIX TCP HTTP/1.1 server serving `/` and `POST /_mg/save`.

**Emitted C99 (`mg --emit-c examples/web_demo.mg`, excerpt):**

```c
typedef struct {
    long long id;
    const char * body;
} Note;

Note save(const char * body) {
    return (Note){ .id = 1LL, .body = body };
}

// Auto-generated RPC route for peak save(...)
} else if (strcmp(method, "POST") == 0 && strcmp(mg_req_path_val, "/_mg/save") == 0) {
    Note _res = save(mg_json_str(body, "body"));
    MgStrBuf _sb = {0};
    mg_sb_add(&_sb, "{");
    mg_sb_add(&_sb, "\"id\":");
    { char _nb[64]; snprintf(_nb, sizeof(_nb), "%lld", (long long)(_res.id)); mg_sb_add(&_sb, _nb); }
    mg_sb_add(&_sb, ",");
    mg_sb_add(&_sb, "\"body\":");
    mg_sb_json_str(&_sb, (_res.body));
    mg_sb_add(&_sb, "}");
    mg_send(cfd, "application/json", _sb.data ? _sb.data : "null");
```

### 3. Diagnostics (`human` vs `--llm`)

Human output:

```text
slipped in main.mg:3:5 — type mismatch on reassignment

    3 | x = "nope"
      |     ^^^^^^

  Try: int
```

Agent output (`mg check --llm`):

```text
ERR main.mg:3:5 | type mismatch on reassignment | fix: int
```

## Built-ins & Modules

| Category | Functions / Syntax |
| :--- | :--- |
| **I/O** | `print(...)` / `bleat(...)`, `input([prompt])` / `sniff([prompt])`, `read_file(path)` / `graze(path)`, `write_file(p, s)` / `carve(p, s)`, `append_file(p, s)` / `stack(p, s)` |
| **Lists & Maps** | `[1, 2, 3]`, `list(T)`, `list_int()`, `list_float()`, `list_text()`, `list_bool()`, `push(xs, v)` / `hoof(xs, v)`, `sort(xs)` / `ridge(xs)`, `map(T)`, `map_int()`, `map_float()`, `map_text()`, `map_bool()`, `has(m, k)`, `del(m, k)`, `keys(m)`, `len(x)` |
| **Text, Time & Base** | `s[i]`, `str(x)`, `int(x)`, `split(s, sep)`, `contains(s, sub)`, `replace(s, old, new[, count])`, `trim(s)`, `lower(s)`, `upper(s)`, `starts_with(s, p)`, `ends_with(s, suf)`, `index_of(s, sub)`, `slice(s, a, b)`, `html_esc(s)`, `now()`, `env(k[, def])`, `to_base(n, b)`, `from_base(s, b)`, `convert_base(s, fb, tb)`, `count_char(s, sub)` |
| **Web (`valley` & `beee`)** | `show(...)`, `html(s)`, `dom_val(id)`, `dom_set(id, v)`, `dom_html(id, h)`, `store_get(k)`, `store_set(k, v)`, `url_path()`, `query_param(k)`, `go(path)`, `on(id, ev, fn)`, `req_path()`, `req_query(k)`, `req_header(k)`, `req_cookie(k)`, `beee.route(path, fn[, ctype=...])`, `beee.app(entry, port=..., title=..., css=..., static=..., head=...)` |
| **Packages (`herd`)** | `herd "./file.mg"` (local modules), `herd "http"` (`http.get`, `http.post`), `herd "cave"` (SQLite: `cave.exec`, `cave.query`, `cave.one`, `cave.esc`), `herd "crypto"` (`sha256`, `rand_hex`, `hash_pass`, `verify_pass`), `herd "json"` (`get`, `int`, `float`, `bool`, `len`, `has`) |

## Compiler Architecture

The compiler is ~5,200 lines of dependency-free C99 built with `-Wall -Wextra -fsanitize=address,undefined`:

```text
src/
  lexer.h / lexer.c               Single-pass scanner producing zero-copy Span tokens (incl. """...""")
  diag.h  / diag.c                Span-based human ("slipped in ...") and --llm diagnostics
  ast.h   / ast.c                 Tagged-union AST nodes allocated in a single Arena
  parser.c                        Recursive-descent + precedence-climbing parser
  runtime_emit.h / runtime_emit.c Per-request Arena, MgStrBuf, maps, crypto, JSON, threaded HTTP/1.1
  gen_c.h / gen_c.c               Scope-checked type inference, C99 emission, routes & static files
  gen_js.h / gen_js.c             Browser JS + async/await RPC emitter for valley functions
  main.c                          CLI driver (run, check, outline, build) + local herd loader
```

## AI Agent Skill

Install [skill/SKILL.md](skill/SKILL.md) into your agent's skills directory (for Antigravity, `~/.gemini/config/skills/mg/SKILL.md`) so agents know the exact `.mg` grammar, built-ins, and `mg outline` / `mg check --llm` workflow in ~400 tokens.

## Contributing

```bash
make && make test
```

`make test` runs the CLI/compiler examples and type-checks the web demos under ASan and UBSan. Looking for a small place to jump in? Check the [`good first issue`](https://github.com/katsyka/mg/labels/good%20first%20issue) list.

## License

[MIT](LICENSE)
