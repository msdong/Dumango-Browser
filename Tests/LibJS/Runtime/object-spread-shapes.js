// Object spread and rest between objects whose shapes the engine remembers the copies for. Every test repeats its copy
// with the same shapes, so that both the first copy and the remembered one run.

function repeat(callback) {
    for (let i = 0; i < 5; ++i) callback(i);
}

test("properties go after those of the literal, or replace them", () => {
    repeat(i => {
        const source = { a: i, b: 2, c: 3 };
        expect({ x: 0, ...source }).toEqual({ x: 0, a: i, b: 2, c: 3 });
        const replaced = { c: 0, x: 1, a: 0, ...source };
        expect(Object.entries(replaced).join(";")).toBe(`c,3;x,1;a,${i};b,2`);
        const twice = { ...source, ...{ b: 4, d: 5 }, ...source };
        expect(Object.entries(twice).join(";")).toBe(`a,${i};b,2;c,3;d,5`);
    });
});

test("a property after the spread replaces the value only", () => {
    repeat(i => {
        const object = { ...{ a: 1, b: 2 }, a: i, c: 3 };
        expect(Object.entries(object).join(";")).toBe(`a,${i};b,2;c,3`);
        expect(Object.getOwnPropertyDescriptor(object, "a")).toEqual({
            value: i,
            writable: true,
            enumerable: true,
            configurable: true,
        });
    });
});

test("one literal sees data properties and accessors", () => {
    let calls = 0;
    const plain = { a: 1, b: 2 };
    const withGetter = {
        get a() {
            ++calls;
            return 7;
        },
        b: 2,
    };
    const copy = source => ({ x: 0, ...source, b: 3 });
    repeat(i => {
        expect(copy(plain)).toEqual({ x: 0, a: 1, b: 3 });
        const copied = copy(withGetter);
        expect(calls).toBe(i + 1);
        expect(Object.getOwnPropertyDescriptor(copied, "a").value).toBe(7);
        expect(copied.b).toBe(3);
    });
});

test("accessors of the literal become data properties", () => {
    repeat(i => {
        let setterCalls = 0;
        const object = {
            get a() {
                return "getter";
            },
            set b(value) {
                ++setterCalls;
            },
            ...{ a: i },
            b: 1,
        };
        expect(setterCalls).toBe(0);
        expect(Object.getOwnPropertyDescriptor(object, "a")).toEqual({
            value: i,
            writable: true,
            enumerable: true,
            configurable: true,
        });
        expect(object.b).toBe(1);
    });
});

test("setters of the prototype do not run", () => {
    let calls = 0;
    Object.defineProperty(Object.prototype, "spreadSetter", {
        configurable: true,
        set() {
            ++calls;
        },
    });
    try {
        const source = Object.defineProperty({}, "spreadSetter", {
            value: 1,
            writable: true,
            enumerable: true,
            configurable: true,
        });
        repeat(() => {
            expect(Object.hasOwn({ x: 0, ...source }, "spreadSetter")).toBeTrue();
            expect(Object.hasOwn({ x: 0, ...source, spreadSetter: 2 }, "spreadSetter")).toBeTrue();
        });
        expect(calls).toBe(0);
    } finally {
        delete Object.prototype.spreadSetter;
    }
});

test("attributes are not copied", () => {
    const frozen = Object.freeze({ a: 1, b: 2 });
    const hidden = Object.defineProperty({ a: 1, b: 2 }, "a", { enumerable: false });
    repeat(() => {
        const copy = { x: 0, ...frozen };
        copy.a = 5;
        expect(copy.a).toBe(5);
        expect(Object.isExtensible(copy)).toBeTrue();
        expect(Object.keys({ x: 0, ...hidden }).join()).toBe("x,b");
        expect({ a: 9, ...hidden }.a).toBe(9);
    });
});

test("symbols are copied and private elements are not", () => {
    const symbol = Symbol("symbol");
    class Instance {
        #secret = 1;
        a = 2;
        [symbol] = 3;
        static secretOf(object) {
            return object.#secret;
        }
        static has(object) {
            return #secret in object;
        }
    }
    repeat(() => {
        const copy = { x: 0, ...new Instance() };
        expect(copy[symbol]).toBe(3);
        expect(copy.a).toBe(2);
        expect(Instance.has(copy)).toBeFalse();
        expect(() => Instance.secretOf(copy)).toThrow(TypeError);
        expect(Object.getPrototypeOf(copy)).toBe(Object.prototype);
    });
});

test("rest leaves out the named properties", () => {
    repeat(i => {
        const source = { a: 1, b: i, c: 3, d: 4 };
        const { b, ["d"]: d, ...rest } = source;
        expect([b, d].join()).toBe(`${i},4`);
        expect(Object.entries(rest).join(";")).toBe("a,1;c,3");
        const { missing, ...all } = source;
        expect(missing).toBeUndefined();
        expect(all).toEqual(source);
        const { a, ...withoutGetter } = {
            get a() {
                return 1;
            },
            b: i,
        };
        expect(Object.entries(withoutGetter).join(";")).toBe(`b,${i}`);
    });
});

test("indexed properties come first", () => {
    repeat(() => {
        const object = { x: 0, ...{ b: 1, 1: "one", 0: "zero" } };
        expect(Object.keys(object).join()).toBe("0,1,x,b");
        expect(Object.keys({ x: 0, ...["a", "b"] }).join()).toBe("0,1,x");
        expect(Object.keys({ x: 0, ..."ab" }).join()).toBe("0,1,x");
    });
});

test("more sources and targets than are remembered", () => {
    const targets = [
        source => ({ a: 0, ...source }),
        source => ({ b: 0, ...source }),
        source => ({ c: 0, ...source }),
        source => ({ d: 0, ...source }),
        source => ({ e: 0, ...source }),
        source => ({ f: 0, ...source }),
    ];
    const names = "abcdef";
    repeat(i => {
        targets.forEach((target, index) => {
            const object = target({ y: i, z: index });
            expect(Object.entries(object).join(";")).toBe(`${names[index]},0;y,${i};z,${index}`);
        });
    });
});

test("objects with many properties", () => {
    const large = {};
    for (let i = 0; i < 100; ++i) large["p" + i] = i;
    const half = {};
    for (let i = 0; i < 50; ++i) half["q" + i] = i;
    const otherHalf = {};
    for (let i = 0; i < 50; ++i) otherHalf["r" + i] = i;
    repeat(() => {
        expect(Object.keys({ x: 0, ...large }).length).toBe(101);
        const both = { ...half, ...otherHalf, x: 1 };
        expect(Object.keys(both).length).toBe(101);
        expect(both.q49 + both.r49 + both.x).toBe(99);
    });
});

test("changing a copy changes neither the source nor other copies", () => {
    const source = { a: 1, b: 2 };
    const copies = [];
    repeat(i => {
        const copy = { x: i, ...source };
        copy.a = i * 10;
        copy["y" + i] = i;
        if (i % 2) delete copy.b;
        copies.push(copy);
    });
    expect(source).toEqual({ a: 1, b: 2 });
    expect(copies.map(copy => Object.entries(copy).join(";")).join("|")).toBe(
        "x,0;a,0;b,2;y0,0|x,1;a,10;y1,1|x,2;a,20;b,2;y2,2|x,3;a,30;y3,3|x,4;a,40;b,2;y4,4"
    );
});
