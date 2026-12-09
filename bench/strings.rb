counts = {}
3000000.times do |i|
  key = "k" + (i % 1000).to_s
  if counts.key?(key)
    counts[key] += 1
  else
    counts[key] = 1
  end
end
total = 0
counts.each { |k, v| total += v * k.length }
puts total
