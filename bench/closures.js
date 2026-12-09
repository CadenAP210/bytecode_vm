function makeCounter() { let n = 0; return (step) => { n = n + step; return n; }; }
const c = makeCounter();
let last = 0;
for (let i = 0; i < 30000000; i++) last = c(1);
console.log(last);
