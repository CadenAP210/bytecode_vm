let xs = [1, 2, 3]
push(xs, 4)
print(xs, len(xs))      # expect: [1, 2, 3, 4] 4
print(xs[0], xs[-1])    # expect: 1 4
xs[1] = "two"
print(xs)               # expect: [1, "two", 3, 4]
print(pop(xs), xs)      # expect: 4 [1, "two", 3]
print([1, 2] + [3])     # expect: [1, 2, 3]
print(slice([1, 2, 3, 4, 5], 1, 3), slice("hello", -3))  # expect: [2, 3] llo
print(join(["a", "b", "c"], "-"), join([1, 2, 3]))      # expect: a-b-c 123
print(range(4), range(2, 5))  # expect: [0, 1, 2, 3] [2, 3, 4]
let nested = [[1, 2], [3, [4]]]
print(nested[1][1][0])  # expect: 4

let m = {name: "kestrel", "year": 2026, 3: "three"}
print(m.name, m["year"], m[3])  # expect: kestrel 2026 three
m.year = m.year + 1
m["new"] = true
print(m.year, m.new, len(m))    # expect: 2027 true 4
print(m.missing)                # expect: nil
print(has(m, "name"), remove(m, "name"), has(m, "name"), len(m))  # expect: true true false 3

# many keys, with deletions in between (exercises resizing and tombstones)
let big = {}
for i in 0..1000 { big[i] = i * i }
for i in 0..1000 { if i % 3 != 0 { remove(big, i) } }
let sum = 0
for k in big { sum += big[k] }
print(len(big), sum)  # expect: 334 111277611

let words = {}
for w in ["a", "b", "a", "c", "a", "b"] {
  if has(words, w) { words[w] += 1 } else { words[w] = 1 }
}
print(words.a, words.b, words.c)  # expect: 3 2 1
print(str(12) + str([1]) + str(nil), num("3.5") + 1, num("x"))  # expect: 12[1]nil 4.5 nil
let s = "hello"
print(s[1], len(s), s == "hel" + "lo")  # expect: e 5 true
