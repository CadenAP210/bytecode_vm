# allocation-heavy: build and walk many binary trees (stresses the garbage collector)
fn make(d) {
  if d == 0 { return [nil, nil] }
  return [make(d - 1), make(d - 1)]
}
fn check(t) {
  if t[0] == nil { return 1 }
  return 1 + check(t[0]) + check(t[1])
}
let total = 0
for i in 0..200 { total += check(make(14)) }
print(total)
