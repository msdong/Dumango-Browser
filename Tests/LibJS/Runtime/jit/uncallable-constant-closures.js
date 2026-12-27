// An inlined callee calls closures of one function, but not where a loop inlines it with a constant that is no function.
// What the inlined closure reads from its function object must stay behind the check of the callee, which the loop never
// gets to, and not move out of the loop on its own.

function makeClosure(k) {
    return x => x + k;
}
function callIf(flag, callback, x) {
    return flag ? callback(x) : 1;
}

test("loops that never call the constant", () => {
    function loop(flag, n) {
        let sum = 0;
        for (let i = 0; i < n; i++) sum += callIf(flag, undefined, i);
        return sum;
    }
    for (let i = 0; i < 200; i++) expect(callIf(true, makeClosure(i), i)).toBe(2 * i);
    for (let i = 0; i < 400; i++) {
        callIf(true, makeClosure(i), i);
        expect(loop(false, 50)).toBe(50);
    }
    expect(() => loop(true, 1)).toThrow(TypeError);
    expect(loop(false, 50)).toBe(50);
});

test("constants of other kinds", () => {
    const object = { a: 1 };
    const loops = [
        (flag, n) => {
            let sum = 0;
            for (let i = 0; i < n; i++) sum += callIf(flag, null, i);
            return sum;
        },
        (flag, n) => {
            let sum = 0;
            for (let i = 0; i < n; i++) sum += callIf(flag, 5, i);
            return sum;
        },
        (flag, n) => {
            let sum = 0;
            for (let i = 0; i < n; i++) sum += callIf(flag, "text", i);
            return sum;
        },
        (flag, n) => {
            let sum = 0;
            for (let i = 0; i < n; i++) sum += callIf(flag, object, i);
            return sum;
        },
        (flag, n) => {
            let sum = 0;
            for (let i = 0; i < n; i++) sum += callIf(flag, Math.abs, i);
            return sum;
        },
    ];
    for (const loop of loops) {
        for (let i = 0; i < 400; i++) {
            callIf(true, makeClosure(i), i);
            expect(loop(false, 50)).toBe(50);
        }
    }
    expect(loops[4](true, 4)).toBe(6);
    expect(() => loops[3](true, 1)).toThrow(TypeError);
});
