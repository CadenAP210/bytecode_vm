let n = 0
while n < 5 { n = n + 1 }
print(n)  # expect: 5

if n == 5 { print("five") } else { print("not") }  # expect: five
if n > 10 {
  print("big")
} else if n > 3 {
  print("medium")  # expect: medium
} else {
  print("small")
}

let total = 0
for i in 0..10 { total += i }
print(total)  # expect: 45

for i in 0..10 {
  if i == 2 { continue }
  if i == 5 { break }
  print(i)
}
# expect: 0
# expect: 1
# expect: 3
# expect: 4

for c in "abc" { print(c) }
# expect: a
# expect: b
# expect: c

let s = 0
for v in [3, 4, 5] { s += v }
print(s)  # expect: 12

# nested loops with break in the inner one
let pairs = 0
for i in 0..4 {
  for j in 0..4 {
    if j > i { break }
    pairs += 1
  }
}
print(pairs)  # expect: 10

# while with locals declared inside the body, break and continue
let k = 0
let hits = []
while true {
  let sq = k * k
  k += 1
  if sq % 2 == 0 { continue }
  if sq > 50 { break }
  push(hits, sq)
}
print(hits)  # expect: [1, 9, 25, 49]
