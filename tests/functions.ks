fn fib(n) {
  if n < 2 { return n }
  return fib(n - 1) + fib(n - 2)
}
print(fib(20))  # expect: 6765

fn noreturn() { let x = 1 }
print(noreturn())  # expect: nil

# closures capture variables, not values
fn counter() {
  let n = 0
  return fn() { n += 1; return n }
}
let c1 = counter()
let c2 = counter()
c1(); c1()
print(c1(), c2())  # expect: 3 1

# two closures sharing one variable
fn pair() {
  let v = 0
  let get = fn() { return v }
  let set = fn(x) { v = x }
  return [get, set]
}
let p = pair()
p[1](42)
print(p[0]())  # expect: 42

# each loop iteration gets its own variable
let fs = []
for i in 0..3 { push(fs, fn() { return i * 10 }) }
print(fs[0](), fs[1](), fs[2]())  # expect: 0 10 20

# closures over closures (upvalues of upvalues)
fn outer() {
  let x = "outer"
  fn middle() {
    fn inner() { return x }
    return inner
  }
  return middle()
}
print(outer()())  # expect: outer

# local recursive functions and higher-order functions
fn compose(f, g) { return fn(x) { return f(g(x)) } }
let inc = fn(x) { return x + 1 }
let dbl = fn(x) { return x * 2 }
print(compose(inc, dbl)(5), compose(dbl, inc)(5))  # expect: 11 12

fn apply_all() {
  fn fact(n) { if n <= 1 { return 1 } return n * fact(n - 1) }
  return fact(10)
}
print(apply_all())  # expect: 3628800
print(fib)  # expect: <fn fib>
