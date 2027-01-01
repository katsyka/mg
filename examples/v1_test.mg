beee "v1-test"
herd "crypto"
herd "json"

/*
  Multiline block comment test
  covering /* inner text without nesting issue
*/
stone Item /* inline */ {
    id: int
    name: text
}

// 1. Multiline string + string helpers
body = """line1
  goat  """
assert_ok = true
if trim(slice(body, 6, 14)) != "goat" { assert_ok = false }
if lower("GOAT") != "goat" { assert_ok = false }
if upper("goat") != "GOAT" { assert_ok = false }
if not starts_with("alpine", "al") { assert_ok = false }
if not ends_with("alpine", "ne") { assert_ok = false }
if index_of("alpine", "pin") != 2 { assert_ok = false }
if html_esc("<b>\"hi\"&'x'</b>") != "&lt;b&gt;&quot;hi&quot;&amp;&#39;x&#39;&lt;/b&gt;" { assert_ok = false }

// 2. list(Stone)
items = list(Item)
push(items, Item { id: 1, name: "ridge" })
push(items, Item { id: 2, name: "summit" })
if len(items) != 2 or items[1].name != "summit" { assert_ok = false }

// 3. Maps (map_int, map_text, has, del, keys, len)
scores = map_int()
scores["yuki"] = 22
scores["kopro"] = 99
if not has(scores, "yuki") or scores["yuki"] != 22 { assert_ok = false }
if len(scores) != 2 { assert_ok = false }
del(scores, "yuki")
if has(scores, "yuki") or len(scores) != 1 { assert_ok = false }
ks = keys(scores)
if len(ks) != 1 or ks[0] != "kopro" { assert_ok = false }

// 4. Time & env
t = now()
if t < 1700000000 { assert_ok = false }
if env("MG_DEFINITELY_UNSET_VAR", "fallback") != "fallback" { assert_ok = false }

// 5. Crypto (SHA-256 NIST test vector + rand_hex + hash_pass/verify_pass)
h = crypto.sha256("abc")
if h != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" {
    assert_ok = false
}
tok = crypto.rand_hex(16)
if len(tok) != 32 { assert_ok = false }
hp = crypto.hash_pass("goat123")
if not crypto.verify_pass("goat123", hp) { assert_ok = false }
if crypto.verify_pass("wrong", hp) { assert_ok = false }

// 6. JSON reader
raw = """{"user":{"name":"Vasiliy","ok":true,"score":98.5},"items":[{"id":7},{"id":9}]}"""
if json.get(raw, "user.name") != "Vasiliy" { assert_ok = false }
if not json.bool(raw, "user.ok") { assert_ok = false }
if json.int(raw, "items.1.id") != 9 { assert_ok = false }
if json.len(raw, "items") != 2 { assert_ok = false }
if not json.has(raw, "user.score") or json.has(raw, "user.nope") { assert_ok = false }

if assert_ok {
    print("ALL PASS")
} else {
    print("FAILED")
}
