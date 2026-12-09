let total = 0
for i in 0..100000000 { total = total + i % 7 }
print(total)
