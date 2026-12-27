// An inlined callee that calls closures gets a constant that is no function: what it reads from the closure must not
// leave the loop without the check of the callee.
function makeCallback(k) { return function (x) { return x + k; }; }
function inner(flag, cb, x) { return flag ? cb(x) : 1; }
function outer(flag, n) {
    let s = 0;
    for (let i = 0; i < n; i++) s += inner(flag, undefined, i);
    return s;
}
for (let r = 0; r < 200; r++) inner(true, makeCallback(r), r);
let sum = 0;
for (let r = 0; r < 400; r++) { inner(true, makeCallback(r), r); sum += outer(false, 50); }
print(sum);
