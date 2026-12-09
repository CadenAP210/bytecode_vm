total = 0
i = 0
while i < 100000000
  total = total + i % 7
  i += 1
end
puts total
