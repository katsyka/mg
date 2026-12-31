beee "core-demo"

stone Goat {
    name: text
    altitude: int
}

fn fib(n: int) -> int {
    if n <= 1 {
        return n
    }
    return fib(n - 1) + fib(n - 2)
}

fn describe(g: Goat) -> text {
    return g.name + " at " + str(g.altitude) + "m"
}

g = Goat { name: "Kopro", altitude: 2840 }
g.altitude = g.altitude + 100
print(describe(g), "len=", len(g.name))

for i in 0..6 {
    if i % 2 == 0 and i > 0 {
        print("even:", i, "fib:", fib(i))
    } else {
        print("odd/zero:", i)
    }
}

k = 3
while k > 0 {
    print("countdown:", -k)
    k = k - 1
}

if g.name == "Kopro" and not (g.altitude < 2000) {
    print("summit reached")
}
