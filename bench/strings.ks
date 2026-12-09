# string building and hash map updates
let counts = {}
for i in 0..3000000 {
  let key = "k" + str(i % 1000)
  if has(counts, key) { counts[key] += 1 } else { counts[key] = 1 }
}
let total = 0
for k in counts { total += counts[k] * len(k) }
print(total)
