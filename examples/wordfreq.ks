# Count word frequencies with a map, then list the most common words.
let text = "the quick brown fox jumps over the lazy dog the dog barks and the fox runs"
let words = []
let word = ""
for c in text + " " {
  if c == " " {
    if len(word) > 0 { push(words, word) }
    word = ""
  } else {
    word = word + c
  }
}
let counts = {}
for w in words { counts[w] = (counts[w] or 0) + 1 }

# simple selection of the top three
let ranked = []
for w in counts { push(ranked, [counts[w], w]) }
for i in 0..3 {
  let best = i
  for j in i + 1..len(ranked) { if ranked[j][0] > ranked[best][0] { best = j } }
  let tmp = ranked[i]; ranked[i] = ranked[best]; ranked[best] = tmp
  print(ranked[i][1], ranked[i][0])
}
