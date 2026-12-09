counts = {}
for i in range(3000000):
    key = "k" + str(i % 1000)
    if key in counts:
        counts[key] += 1
    else:
        counts[key] = 1
total = 0
for k in counts:
    total += counts[k] * len(k)
print(total)
