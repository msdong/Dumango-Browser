// JIT code unboxes and boxes doubles that are surely no int32 in place, and all other numbers out of line. Results
// that are int32 values have to be boxed as such, for Map keys and strict comparisons with them to find them.
//
// NB: The functions come from new Function, so that each run of a test (see LIBJS_TEST_REPEAT) compiles new ones.

function compiled(parameters, body, warm_up) {
    const f = new Function(...parameters, body);
    jit.prepare(f);
    for (let i = 0; i < 10; ++i) warm_up(f);
    expect(jit.compile(f)).toBe(jit.enabled);
    return f;
}

const numbers = [
    0,
    -0,
    1,
    -1,
    0.5,
    -0.5,
    1.5,
    0.1,
    2 ** 21 + 0.5,
    2 ** 22 - 1,
    2 ** 30 + 0.5,
    2 ** 31 - 1,
    2 ** 31 - 0.5,
    2 ** 31,
    -(2 ** 31),
    -(2 ** 31) - 1,
    -(2 ** 31) - 0.5,
    2 ** 32,
    2 ** 53 - 1,
    1e300,
    -1e300,
    5e-324,
    -5e-324,
    Infinity,
    -Infinity,
    NaN,
];

describe("doubles in compiled code", () => {
    test("numbers survive being unboxed and boxed", () => {
        const times = compiled(["o", "x"], "return o.x * x;", f => f({ x: 1.5 }, 2.25));
        for (const number of numbers) {
            expect(Object.is(times({ x: number }, 1), number)).toBeTrue();
            expect(Object.is(times({ x: 1 }, number), number)).toBeTrue();
        }
    });

    test("results with int32 values equal int32 values", () => {
        const half = compiled(["x"], "return x * 0.5;", f => f(1.5));
        for (const integer of [0, 1, -1, 12345, 2 ** 22, 2 ** 31 - 1, -(2 ** 31)]) {
            const result = half(integer * 2);
            expect(result === integer).toBeTrue();
            expect(new Map([[integer, "found"]]).get(result)).toBe("found");
            expect([integer].indexOf(result)).toBe(0);
        }
    });

    test("NaNs with any payload become the one NaN", () => {
        const bits = new BigUint64Array(1);
        const doubles = new Float64Array(bits.buffer);
        const load = compiled(["a", "o"], "o.x = a[0]; return o.x;", f => f(new Float64Array([1.5]), { x: 0.5 }));
        // NB: These would be an object, a string, undefined and an int32 if they were taken for values.
        for (const pattern of [
            0xfff9000000001000n,
            0xfffa000000001000n,
            0x7ffe000000000000n,
            0x7ffa000000000001n,
            0x7ff8000000000001n,
            0xfff8000000000000n,
            0x7ff0000000000001n,
        ]) {
            bits[0] = pattern;
            const o = { x: 0.5 };
            const result = load(doubles, o);
            expect(typeof result).toBe("number");
            expect(result).toBeNaN();
            expect(o.x).toBeNaN();
        }
    });

    test("values that are no numbers leave the code", () => {
        const values = [undefined, null, true, false, "3", "x", {}, { valueOf: () => 7 }];
        for (const value of values) {
            const minus = compiled(["o", "x"], "return o.x - x;", f => f({ x: 1.5 }, 0.25));
            expect(Object.is(minus({ x: value }, 0.5), Number(value) - 0.5)).toBeTrue();
        }
        const minus = compiled(["o", "x"], "return o.x - x;", f => f({ x: 1.5 }, 0.25));
        expect(() => minus({ x: Symbol() }, 0.5)).toThrow(TypeError);
        expect(() => minus({ x: 1n }, 0.5)).toThrow(TypeError);
    });
});
