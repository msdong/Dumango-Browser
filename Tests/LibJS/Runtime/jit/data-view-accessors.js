// JIT code calls the accessors of DataView.prototype through runtime helpers, without a native frame. The helpers
// decline for everything the builtins convert or throw for.
//
// NB: The functions come from new Function, so that each run of a test (see LIBJS_TEST_REPEAT) compiles new ones.

function compiled(parameters, body, warm_up) {
    const f = new Function(...parameters, body);
    jit.prepare(f);
    for (let i = 0; i < 10; ++i) warm_up(f);
    expect(jit.compile(f)).toBe(jit.enabled);
    return f;
}

const elements = [
    ["Int8", 1, [0, 1, -1, 127, 128, 255, -129, 1.9, -1.9, 2 ** 31, NaN, Infinity]],
    ["Uint8", 1, [0, 1, -1, 127, 128, 255, 256, 1.9, -1.9, 2 ** 31, NaN, -Infinity]],
    ["Int16", 2, [0, 1, -1, 0x1234, 0x8000, 0xffff, 65537, 2 ** 33 + 5, NaN]],
    ["Uint16", 2, [0, 1, -1, 0x1234, 0x8000, 0xffff, 65537, 2 ** 33 + 5, NaN]],
    ["Int32", 4, [0, 1, -1, 0x12345678, 2 ** 31, 2 ** 32 + 7, -(2 ** 31) - 1, 1e300, NaN]],
    ["Uint32", 4, [0, 1, -1, 0x12345678, 2 ** 31, 2 ** 32 - 1, 2 ** 32 + 7, 1e300, NaN]],
    ["Float32", 4, [0, -0, 1.5, 0.1, 1e300, -1e-300, NaN, -Infinity]],
    ["Float64", 8, [0, -0, 1.5, 0.1, 1e300, 5e-324, NaN, -Infinity]],
];

const getter = type => compiled(["v", "i", "e"], `return v.get${type}(i, e);`, f => f(new DataView(new ArrayBuffer(8)), 0, true));
const setter = type => compiled(["v", "i", "x", "e"], `return v.set${type}(i, x, e);`, f => f(new DataView(new ArrayBuffer(8)), 0, 1, true));

describe("DataView accessors in compiled code", () => {
    test("elements are stored and read like by typed arrays", () => {
        for (const [type, size, values] of elements) {
            const [get, set] = [getter(type), setter(type)];
            const buffer = new ArrayBuffer(32);
            const bytes = new Uint8Array(buffer);
            const view = new DataView(buffer, 3, 20);
            const array = new globalThis[`${type}Array`](1);
            const expected = new Uint8Array(array.buffer);
            for (const value of values) {
                array[0] = value;
                for (const index of [0, 1, 5, 20 - size]) {
                    for (const little of [true, false, 1, 0, "x", "", {}, null, undefined]) {
                        bytes.fill(0xaa);
                        expect(set(view, index, value, little)).toBeUndefined();
                        const stored = [...bytes.slice(3 + index, 3 + index + size)];
                        expect(little || size === 1 ? stored : stored.reverse()).toEqual([...expected]);
                        expect(bytes.filter(byte => byte !== 0xaa).length <= size).toBeTrue();
                        expect(bytes[2 + index]).toBe(0xaa);
                        expect(bytes[3 + index + size]).toBe(0xaa);
                        expect(get(view, index, little)).toBe(array[0]);
                    }
                }
            }
        }
    });

    test("absent arguments", () => {
        const view = new DataView(new ArrayBuffer(8));
        const make = body => compiled(["v"], body, f => f(new DataView(new ArrayBuffer(8))));
        make("v.setUint16(2, 0x1234);")(view);
        expect(view.getUint8(2)).toBe(0x12);
        expect(make("return v.getUint16(2);")(view)).toBe(0x1234);
        make("v.setUint8(0, 7);")(view);
        expect(make("return v.getUint8();")(view)).toBe(7);
        make("v.setUint8(0);")(view);
        expect(view.getUint8(0)).toBe(0);
    });

    test("places outside the view throw", () => {
        for (const [type, size] of elements) {
            const [get, set] = [getter(type), setter(type)];
            const view = new DataView(new ArrayBuffer(24), 4, 12);
            for (const index of [12 - size + 1, 12, 100, -1, 2 ** 31 - 1, -(2 ** 31), 2 ** 40, Infinity]) {
                expect(() => get(view, index)).toThrow(RangeError);
                expect(() => set(view, index, 1)).toThrow(RangeError);
            }
            expect(get(view, 12 - size)).toBe(0);
        }
    });

    test("arguments are converted, in order", () => {
        const [get, set] = [getter("Int16"), setter("Int16")];
        const view = new DataView(new ArrayBuffer(8));
        const log = [];
        const index = { valueOf: () => (log.push("index"), 2) };
        const value = { valueOf: () => (log.push("value"), 0x0102) };
        set(view, index, value);
        expect(log).toEqual(["index", "value"]);
        expect(get(view, "2")).toBe(0x0102);
        expect(get(view, 2.7, true)).toBe(0x0201);
        expect(() => set(view, 0, 1n)).toThrow(TypeError);
        expect(() => set(view, 0, Symbol())).toThrow(TypeError);
        expect(() => get(view, Symbol())).toThrow(TypeError);
    });

    test("receivers that are no DataView throw", () => {
        const get = compiled(["v"], "return DataView.prototype.getUint8.call(v, 0);", f => f(new DataView(new ArrayBuffer(8))));
        for (const receiver of [new Uint8Array(8), new ArrayBuffer(8), {}, 1, "view", undefined, null])
            expect(() => get(receiver)).toThrow(TypeError);
        expect(get(new DataView(new ArrayBuffer(8)))).toBe(0);
    });

    test("detached and resized buffers", () => {
        const [get, set] = [getter("Uint8"), setter("Uint8")];
        const buffer = new ArrayBuffer(8, { maxByteLength: 16 });
        const tracking = new DataView(buffer, 2);
        const fixed = new DataView(buffer, 2, 6);
        set(tracking, 5, 9);
        expect(get(fixed, 5)).toBe(9);
        expect(() => get(tracking, 6)).toThrow(RangeError);
        buffer.resize(16);
        expect(get(tracking, 13)).toBe(0);
        expect(() => get(fixed, 6)).toThrow(RangeError);
        buffer.resize(7);
        expect(get(tracking, 4)).toBe(0);
        expect(() => get(tracking, 5)).toThrow(RangeError);
        expect(() => get(fixed, 0)).toThrow(TypeError);
        buffer.resize(1);
        expect(() => get(tracking, 0)).toThrow(TypeError);

        const other = new ArrayBuffer(8);
        const view = new DataView(other);
        set(view, 0, 1);
        detachArrayBuffer(other);
        expect(() => get(view, 0)).toThrow(TypeError);
        expect(() => set(view, 0, 1)).toThrow(TypeError);
    });

    test("stores are seen by typed arrays in the same function", () => {
        const f = compiled(
            ["v", "a"],
            "const before = a[1]; v.setUint8(1, before + 1); const between = a[1]; a[1] = 40; return [before, between, v.getUint8(1)];",
            f => f(new DataView(new ArrayBuffer(8)), new Uint8Array(8))
        );
        const array = new Uint8Array(8);
        expect(f(new DataView(array.buffer), array)).toEqual([0, 1, 40]);
        expect(f(new DataView(array.buffer), array)).toEqual([40, 41, 40]);
    });
});
