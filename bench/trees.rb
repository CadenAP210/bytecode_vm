def make(d)
  return [nil, nil] if d == 0
  [make(d - 1), make(d - 1)]
end
def check(t)
  return 1 if t[0].nil?
  1 + check(t[0]) + check(t[1])
end
total = 0
200.times { total += check(make(14)) }
puts total
