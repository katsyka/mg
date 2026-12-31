beee "web-demo"

stone Note {
    id: int
    body: text
}

peak save(body: text) -> Note {
    return Note { id: 1, body: body }
}

peak add(a: int, b: int) -> int {
    return a + b
}

valley page() {
    html("<h1>Mountain Goat Web</h1>")
    n = save("climbed it")
    show("Saved:", n.id, n.body)
    sum = add(40, 2)
    show("40 + 2 =", sum)
}

beee.app(page, port=7192)
