fn inner() { return 1 + "x" }
fn outer() { return inner() }
print("before")  # expect: before
outer()
# error: cannot add number and string
# error: in inner
# error: in outer
