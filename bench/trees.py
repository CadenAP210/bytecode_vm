def make(d):
    if d == 0:
        return [None, None]
    return [make(d - 1), make(d - 1)]
def check(t):
    if t[0] is None:
        return 1
    return 1 + check(t[0]) + check(t[1])
total = 0
for i in range(200):
    total += check(make(14))
print(total)
