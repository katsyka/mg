beee "goat-notes"
herd "cave"
herd "crypto"

stone Post {
    id: int
    author: text
    body: text
    created: int
}

peak init_db() -> text {
    cave.exec("/tmp/mg_site_demo.db", "CREATE TABLE IF NOT EXISTS posts(id INTEGER PRIMARY KEY AUTOINCREMENT, author TEXT, body TEXT, created INTEGER);")
    return "ok"
}

peak add_post(author: text, body: text) -> Post {
    a = trim(author)
    b = trim(body)
    if a == "" { a = "anon" }
    ts = now()
    cave.exec("/tmp/mg_site_demo.db", "INSERT INTO posts(author, body, created) VALUES('" + cave.esc(a) + "', '" + cave.esc(b) + "', " + str(ts) + ");")
    rid = int(cave.one("/tmp/mg_site_demo.db", "SELECT COALESCE(MAX(id), 0) FROM posts;"))
    return Post { id: rid, author: a, body: b, created: ts }
}

peak list_posts() -> [Post] {
    rows = cave.query("/tmp/mg_site_demo.db", "SELECT id || '|' || author || '|' || body || '|' || created FROM posts ORDER BY id DESC LIMIT 20;")
    out = list(Post)
    for r in rows {
        parts = split(r, "|")
        if len(parts) >= 4 {
            push(out, Post { id: int(parts[0]), author: parts[1], body: parts[2], created: int(parts[3]) })
        }
    }
    return out
}

peak rss_feed() -> text {
    posts = list_posts()
    xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><rss version=\"2.0\"><channel><title>Goat Notes</title>"
    for p in posts {
        xml = xml + "<item><title>" + html_esc(p.author) + "</title><description>" + html_esc(p.body) + "</description></item>"
    }
    return xml + "</channel></rss>"
}

valley render_posts() {
    posts = list_posts()
    h = ""
    for p in posts {
        h = h + "<p><strong>" + html_esc(p.author) + "</strong>: " + html_esc(p.body) + "</p>"
    }
    dom_html("feed", h)
}

valley submit_post() {
    a = dom_val("author")
    b = dom_val("body")
    if trim(b) != "" {
        add_post(a, b)
        dom_set("body", "")
        render_posts()
    }
}

valley page() {
    init_db()
    html("""
      <h1>Goat Notes</h1>
      <p>Path: <span id="p"></span></p>
      <form id="post-form">
        <input id="author" placeholder="Name" />
        <textarea id="body" placeholder="Write a note..."></textarea>
        <button type="submit">Post</button>
      </form>
      <div id="feed"></div>
    """)
    dom_set("p", url_path())
    on("post-form", "submit", submit_post)
    render_posts()
}

beee.route("/rss.xml", rss_feed, ctype="application/xml; charset=utf-8")

beee.app(
    page,
    port=7196,
    title="Goat Notes",
    css="/style.css",
    static="/root/mg/examples/public"
)
