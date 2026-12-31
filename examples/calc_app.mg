beee "calc-feed"
herd "cave"

peak init_db() -> text {
    cave.exec("/root/mg/calc_app.db", "CREATE TABLE IF NOT EXISTS users(name TEXT UNIQUE, pass TEXT); CREATE TABLE IF NOT EXISTS feed(id INTEGER PRIMARY KEY AUTOINCREMENT, user TEXT, expr TEXT, result TEXT);")
    return "ok"
}

peak register_user(name: text, pass: text) -> text {
    if len(name) < 2 or len(pass) < 3 {
        return "err:username >= 2 and password >= 3 chars"
    }
    u = cave.esc(name)
    p = cave.esc(pass)
    existing = cave.one("/root/mg/calc_app.db", "SELECT name FROM users WHERE name='" + u + "';")
    if existing != "" {
        return "err:username already taken"
    }
    cave.exec("/root/mg/calc_app.db", "INSERT INTO users(name, pass) VALUES('" + u + "', '" + p + "');")
    return "ok:" + name
}

peak login_user(name: text, pass: text) -> text {
    u = cave.esc(name)
    p = cave.esc(pass)
    found = cave.one("/root/mg/calc_app.db", "SELECT name FROM users WHERE name='" + u + "' AND pass='" + p + "';")
    if found == "" {
        return "err:wrong username or password"
    }
    return "ok:" + found
}

peak calculate(user: text, a: int, op: text, b: int) -> text {
    if user == "" {
        return "err:login first"
    }
    res = 0
    if op == "+" { res = a + b }
    else if op == "-" { res = a - b }
    else if op == "*" { res = a * b }
    else if op == "/" {
        if b == 0 { return "err:divide by zero" }
        res = a / b
    } else if op == "%" {
        if b == 0 { return "err:divide by zero" }
        res = a % b
    } else {
        return "err:unknown op"
    }
    expr = str(a) + " " + op + " " + str(b)
    cave.exec("/root/mg/calc_app.db", "INSERT INTO feed(user, expr, result) VALUES('" + cave.esc(user) + "', '" + cave.esc(expr) + "', '" + str(res) + "');")
    return str(res)
}

peak get_feed() -> text {
    rows = cave.query("/root/mg/calc_app.db", "SELECT user || ': ' || expr || ' = ' || result FROM feed ORDER BY id DESC LIMIT 25;")
    out = ""
    for row in rows {
        out = out + row + "\n"
    }
    return out
}

valley render_account() {
    u = store_get("mg_user")
    if u == "" {
        dom_set("acct", "not signed in")
    } else {
        dom_html("acct", "signed in as <b>" + u + "</b> <button onclick='do_logout()'>logout</button>")
    }
}

valley refresh_feed() {
    data = get_feed()
    if data == "" {
        dom_set("feed", "(no calculations yet)")
    } else {
        dom_set("feed", data)
    }
}

valley do_register() {
    r = register_user(dom_val("u"), dom_val("p"))
    if contains(r, "ok:") {
        store_set("mg_user", replace(r, "ok:", "", 1))
        dom_set("auth_msg", "registered")
        render_account()
    } else {
        dom_set("auth_msg", r)
    }
}

valley do_login() {
    r = login_user(dom_val("u"), dom_val("p"))
    if contains(r, "ok:") {
        store_set("mg_user", replace(r, "ok:", "", 1))
        dom_set("auth_msg", "logged in")
        render_account()
    } else {
        dom_set("auth_msg", r)
    }
}

valley do_logout() {
    store_set("mg_user", "")
    dom_set("auth_msg", "logged out")
    render_account()
}

valley do_calc() {
    u = store_get("mg_user")
    r = calculate(u, int(dom_val("a")), dom_val("op"), int(dom_val("b")))
    dom_set("res", "= " + r)
    refresh_feed()
}

valley page() {
    init_db()
    html("<style>input,select,button{background:#151719;color:#f4f5f6;border:1px solid #2a2d32;padding:8px 10px;margin:4px;font-family:monospace}button{cursor:pointer}pre{background:#111315;padding:14px;line-height:1.6}</style>")
    html("<h2>mg calc + feed</h2>")
    html("<div id='acct'></div>")
    html("<div><input id='u' placeholder='username'><input id='p' type='password' placeholder='password'><button onclick='do_register()'>register</button><button onclick='do_login()'>login</button> <span id='auth_msg'></span></div>")
    html("<hr style='border:0;border-top:1px solid #222;margin:18px 0'>")
    html("<div><input id='a' value='12' style='width:80px'><select id='op'><option>+</option><option>-</option><option>*</option><option>/</option><option>%</option></select><input id='b' value='30' style='width:80px'><button onclick='do_calc()'>calc</button> <span id='res'></span></div>")
    html("<h3>feed</h3><pre id='feed'></pre>")
    render_account()
    refresh_feed()
}

beee.app(page, port=7195)
