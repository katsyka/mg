beee "herd-demo"
herd "./math_lib.mg"
herd "http"

print("square(7) =", square(7))
body = http.get("http://127.0.0.1:7190/")
print("fetched bytes:", len(body))
