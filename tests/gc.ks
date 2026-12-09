# allocates far more than fits before the first collection; only live data must survive
fn make_tree(depth) {
  if depth == 0 { return [nil, nil] }
  return [make_tree(depth - 1), make_tree(depth - 1)]
}
fn check(t) {
  if t[0] == nil { return 1 }
  return 1 + check(t[0]) + check(t[1])
}
let keep = make_tree(10)
let total = 0
for i in 0..200 { total += check(make_tree(8)) }
print(total, check(keep))  # expect: 102200 2047

# strings built in a loop, then looked up: interning must survive collections
let parts = {}
for i in 0..5000 { parts["key" + str(i)] = i }
print(parts["key4999"], parts["key" + "0"])  # expect: 4999 0

# closures that outlive their frames keep their captured values alive
fn make_adders() {
  let out = []
  for i in 0..100 {
    let label = "adder" + str(i)
    push(out, fn(x) { return label + ":" + str(x + i) })
  }
  return out
}
let adders = make_adders()
let junk = []
for i in 0..20000 { push(junk, [i, str(i)]) }
junk = nil
print(adders[7](1), adders[99](1))  # expect: adder7:8 adder99:100
