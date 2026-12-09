def make_counter
  n = 0
  ->(step) { n = n + step; n }
end
c = make_counter
last = 0
30000000.times { last = c.(1) }
puts last
