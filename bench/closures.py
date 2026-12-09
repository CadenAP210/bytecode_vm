def make_counter():
    n = 0
    def inc(step):
        nonlocal n
        n = n + step
        return n
    return inc
c = make_counter()
last = 0
for i in range(30000000):
    last = c(1)
print(last)
