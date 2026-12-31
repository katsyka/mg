beee "lists-demo"

xs = [10, 20, 30]
push(xs, 40)
xs[1] = 99
print("len:", len(xs), "item1:", xs[1])

for x in xs {
    print("item:", x)
}

names = ["Kopro", "Yuki"]
push(names, "Goat")
for n in names {
    print("hello", n)
}

age_txt = input("enter age: ")
age = int(age_txt)
print("next year:", age + 1)
