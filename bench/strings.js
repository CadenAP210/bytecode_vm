const counts = new Map();
for (let i = 0; i < 3000000; i++) {
  const key = "k" + String(i % 1000);
  if (counts.has(key)) counts.set(key, counts.get(key) + 1); else counts.set(key, 1);
}
let total = 0;
for (const [k, v] of counts) total += v * k.length;
console.log(total);
