# arithmetic, precedence and printing
print(1 + 2 * 3)            # expect: 7
print((1 + 2) * 3)          # expect: 9
print(7 % 3, -7 % 3, 7 % -3)  # expect: 1 2 -2
print(10 / 4)               # expect: 2.5
print(-2 - -3)              # expect: 1
print(1e3, 0.1 + 0.2)       # expect: 1000 0.3
print(2 < 3, 3 <= 2, "a" < "b", 1 == 1.0)  # expect: true false true true
print(nil, true, false)     # expect: nil true false
print(!nil, !0, !"")        # expect: true false false
print(nil or "x", 0 and 5, false and crash())  # expect: x 5 false
print("con" + "cat")        # expect: concat
print("tab\tq\"uote\"")     # expect: tab	q"uote"
let a = 1; let b = 2; print(a + b)  # expect: 3
let x = 10
x += 5
x -= 3
x *= 2
x /= 4
print(x)                    # expect: 6
print(type(1), type("s"), type([]), type({}), type(nil), type(print))  # expect: number string list map nil function
