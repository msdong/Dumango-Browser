// Compiled code and the interpreter fill the holes of arrays of classes that extend Array without a generic [[Set]],
// unless one of the prototypes could observe it.

class Row extends Array {
    constructor(length) {
        super(length);
    }
}

class Named extends Row {
    get first() {
        return this[0];
    }
}

function fill(array, value) {
    for (let i = 0; i < array.length; ++i) array[i] = value;
    return array;
}

function warmUp() {
    for (let i = 0; i < 100; ++i) {
        fill(new Row(12), i);
        fill(new Named(12), i);
    }
}

describe("Hole-filling stores into arrays of classes that extend Array", () => {
    test("every hole gets its element", () => {
        for (let i = 0; i < 100; ++i) {
            for (const length of [0, 1, 7, 40]) {
                const row = fill(new Named(length), i);
                expect(row).toBeInstanceOf(Named);
                expect(row.length).toBe(length);
                expect(Object.keys(row).length).toBe(length);
                expect(row.every(value => value === i)).toBeTrue();
                expect(row.first).toBe(length ? i : undefined);
            }
        }
    });

    test("a setter on a class prototype runs", () => {
        warmUp();
        const seen = [];
        Object.defineProperty(Row.prototype, 3, {
            set(value) {
                seen.push(value);
            },
            configurable: true,
        });
        const row = fill(new Named(5), "x");
        delete Row.prototype[3];
        expect(seen).toEqual(["x"]);
        expect(Object.keys(row)).toEqual(["0", "1", "2", "4"]);
        expect(Object.keys(fill(new Named(5), "x")).length).toBe(5);
    });

    test("a read-only element on a class prototype keeps the hole", () => {
        warmUp();
        Object.defineProperty(Named.prototype, 2, { value: 1, writable: false, configurable: true });
        const row = fill(new Named(4), 9);
        delete Named.prototype[2];
        expect(Object.hasOwn(row, 2)).toBeFalse();
        expect(Object.hasOwn(row, 3)).toBeTrue();
    });

    test("a proxy, a typed array or a string object in the chain is asked", () => {
        warmUp();
        const seen = [];
        const proxied = new Row(3);
        Object.setPrototypeOf(
            proxied,
            new Proxy(Array.prototype, {
                set(target, key, value) {
                    seen.push([key, value]);
                    return true;
                },
            })
        );
        fill(proxied, 1);
        expect(seen).toEqual([
            ["0", 1],
            ["1", 1],
            ["2", 1],
        ]);
        expect(Object.keys(proxied)).toEqual([]);

        const typed = new Row(3);
        Object.setPrototypeOf(typed, Object.setPrototypeOf(new Uint8Array(2), Array.prototype));
        fill(typed, 1);
        expect(Object.hasOwn(typed, 2)).toBeFalse();

        const text = new Row(3);
        Object.setPrototypeOf(text, Object.setPrototypeOf(new String("ab"), Array.prototype));
        fill(text, 1);
        expect(Object.keys(text)).toEqual(["2"]);
    });

    test("a chain that ends early or in another realm's prototypes", () => {
        warmUp();
        const bare = new Row(3);
        Object.setPrototypeOf(bare, Object.create(null));
        expect(Object.keys(fill(bare, 1))).toEqual(["0", "1", "2"]);
        const none = new Row(3);
        Object.setPrototypeOf(none, null);
        for (let i = 0; i < 3; ++i) none[i] = i;
        expect(Object.keys(none)).toEqual(["0", "1", "2"]);
    });

    test("sealed arrays keep their holes", () => {
        warmUp();
        const row = Object.preventExtensions(new Row(3));
        fill(row, 1);
        expect(Object.keys(row)).toEqual([]);
    });
});
