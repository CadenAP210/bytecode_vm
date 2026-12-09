n = 10000000
composite = []
(n + 1).times { composite << false }
count = 0
i = 2
while i <= n
  unless composite[i]
    count += 1
    j = i * i
    while j <= n
      composite[j] = true
      j += i
    end
  end
  i += 1
end
puts count
