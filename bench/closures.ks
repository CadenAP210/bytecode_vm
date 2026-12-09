# calling closures that update captured variables
fn make_counter() {
  let n = 0
  return fn(step) { n = n + step; return n }
}
let c = make_counter()
let last = 0
for i in 0..30000000 { last = c(1) }
print(last)
