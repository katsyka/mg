beee "ege-demo"

// Task 12 style string rewriting
s = "111111"
while contains(s, "111") {
    s = replace(s, "111", "2", 1)
}
print("task12:", s)

// Task 24 style file scan + continue
raw = read_file("/tmp/ege24_test.txt")
cur = 0
best = 0
for i in 0..len(raw) {
    if raw[i] != "A" {
        cur = 0
        continue
    }
    cur = cur + 1
    if cur > best {
        best = cur
    }
}
print("task24:", best)

// Task 25 style smallest divisor with break
n = 143
smallest = n
for d in 2..n {
    if n % d == 0 {
        smallest = d
        break
    }
}
print("task25:", smallest)

// Task 26 style list_int + sort
nums = list_int()
for tok in split("50 10 30 20", " ") {
    push(nums, int(tok))
}
sort(nums)
print("task26 min/max:", nums[0], nums[len(nums) - 1])
