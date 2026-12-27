// JIT code calls Map.prototype.set, Set.prototype.has and add, and WeakMap.prototype.get and has through runtime
// helpers, without a native frame. The helpers decline for receivers of another kind.
//
// NB: The functions come from new Function, so that each run of a test (see LIBJS_TEST_REPEAT) compiles new ones.

function compiled(parameters, body, warm_up) {
    const f = new Function(...parameters, body);
    jit.prepare(f);
    for (let i = 0; i < 10; ++i) warm_up(f);
    expect(jit.compile(f)).toBe(jit.enabled);
    return f;
}

const mapSet = () => compiled(["m", "k", "v"], "return m.set(k, v);", f => f(new Map(), 1, 2));
const setAdd = () => compiled(["s", "v"], "return s.add(v);", f => f(new Set(), 1));
const setHas = () => compiled(["s", "v"], "return s.has(v);", f => f(new Set(), 1));
const weakGet = () => compiled(["w", "k"], "return w.get(k);", f => f(new WeakMap(), {}));
const weakHas = () => compiled(["w", "k"], "return w.has(k);", f => f(new WeakMap(), {}));

describe("Collection builtins in compiled code", () => {
    test("Map.prototype.set", () => {
        const set = mapSet();
        const map = new Map();
        const object = {};
        expect(set(map, -0, "zero")).toBe(map);
        set(map, NaN, "nan");
        set(map, "text", 1);
        set(map, "te" + "xt", 2);
        set(map, object, 3);
        expect([...map]).toEqual([[0, "zero"], [NaN, "nan"], ["text", 2], [object, 3]]);
        expect(Object.is([...map.keys()][0], 0)).toBeTrue();
        for (let i = 0; i < 1000; ++i) set(map, `key ${i}`, { i });
        gc();
        for (let i = 0; i < 1000; ++i) expect(map.get(`key ${i}`).i).toBe(i);
    });

    test("Set.prototype.add and has", () => {
        const [add, has] = [setAdd(), setHas()];
        const set = new Set();
        const object = {};
        for (const value of [-0, NaN, "text", object, 1n, undefined]) {
            expect(has(set, value)).toBeFalse();
            expect(add(set, value)).toBe(set);
            expect(has(set, value)).toBeTrue();
            add(set, value);
        }
        expect(set.size).toBe(6);
        expect(has(set, 0)).toBeTrue();
        expect(has(set, 1)).toBeFalse();
        expect(Object.is([...set][0], 0)).toBeTrue();
    });

    test("WeakMap.prototype.get and has", () => {
        const [get, has] = [weakGet(), weakHas()];
        const [key, symbol] = [{}, Symbol("key")];
        const map = new WeakMap([[key, 1], [symbol, undefined]]);
        expect(get(map, key)).toBe(1);
        expect(get(map, symbol)).toBeUndefined();
        expect(has(map, key)).toBeTrue();
        expect(has(map, symbol)).toBeTrue();
        for (const other of [{}, 1, "key", undefined, null, Symbol.for("registered")]) {
            expect(get(map, other)).toBeUndefined();
            expect(has(map, other)).toBeFalse();
        }
    });

    test("changes while iterating and lookups after changes", () => {
        const f = compiled(
            ["s", "m"],
            "const seen = []; for (const value of s) { seen.push(value, m.has(value)); if (value < 3) { s.add(value + 1); m.set(value + 1, value); } } return seen;",
            f => f(new Set([1]), new Map())
        );
        expect(f(new Set([1]), new Map())).toEqual([1, false, 2, true, 3, true]);
    });

    test("receivers of another kind throw", () => {
        const functions = [
            [compiled(["r"], "return Map.prototype.set.call(r, 1, 2);", f => f(new Map())), Map],
            [compiled(["r"], "return Set.prototype.add.call(r, 1);", f => f(new Set())), Set],
            [compiled(["r"], "return Set.prototype.has.call(r, 1);", f => f(new Set())), Set],
            [compiled(["r"], "return WeakMap.prototype.get.call(r, 1);", f => f(new WeakMap())), WeakMap],
            [compiled(["r"], "return WeakMap.prototype.has.call(r, 1);", f => f(new WeakMap())), WeakMap],
        ];
        for (const [f, kind] of functions) {
            for (const receiver of [new Map(), new Set(), new WeakMap(), new WeakSet(), {}, 1, "s", undefined, null]) {
                if (receiver instanceof kind) f(receiver);
                else expect(() => f(receiver)).toThrow(TypeError);
            }
        }
    });
});
