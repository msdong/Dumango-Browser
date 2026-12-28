// JIT code that inlines the construct of a base class adds the fields and
// private methods to the new object itself and inlines the initializers of the
// fields. These tests run every construct many times, so that with a low JIT
// threshold it is compiled.

const iterations = 100;

describe("instance elements in JIT code", () => {
    test("literals, functions and missing initializers in order", () => {
        const defaults = { list: [1] };
        class C {
            static shared = defaults;
            number = 1;
            text = "text";
            shared = C.shared.list;
            none;
            list = [this.number, this.text];
            map = {};
            nothing = null;
        }
        function construct() {
            return new C();
        }
        let previous = null;
        for (let i = 0; i < iterations; ++i) {
            const object = construct();
            expect(Object.keys(object)).toEqual(["number", "text", "shared", "none", "list", "map", "nothing"]);
            expect(object.shared).toBe(defaults.list);
            expect(object.none).toBeUndefined();
            expect(object.list).toEqual([1, "text"]);
            expect(object.nothing).toBeNull();
            if (previous) {
                expect(object.list === previous.list).toBeFalse();
                expect(object.map === previous.map).toBeFalse();
            }
            previous = object;
        }
        expect(Object.getOwnPropertyDescriptor(construct(), "list")).toEqual({
            value: [1, "text"],
            writable: true,
            enumerable: true,
            configurable: true,
        });
    });

    test("elements the runtime adds stay on the object that code after the first run sees", () => {
        class PrivateField {
            #value = eval("5");
            get value() {
                return this.#value;
            }
        }
        class PublicField {
            field = class {
                static value = 6;
            }.value;
        }
        class PrivateMethod {
            field = eval("7");
            #method() {
                return this.field;
            }
            call() {
                return this.#method();
            }
        }
        // NB: Nothing uses the objects until the last call, whose branch never ran before.
        function construct(use) {
            const a = new PrivateField();
            const b = new PublicField();
            const c = new PrivateMethod();
            if (use) return [a.value, b.field, c.call()];
            return null;
        }
        for (let i = 0; i < iterations; ++i) {
            expect(construct(false)).toBeNull();
        }
        expect(construct(true)).toEqual([5, 6, 7]);
    });

    test("fields come before the parameters and the body", () => {
        const log = [];
        class C {
            a = log.push("a");
            constructor(x = log.push("parameter")) {
                log.push("body");
                this.x = x;
            }
            b = log.push("b");
        }
        function construct() {
            log.length = 0;
            return new C();
        }
        for (let i = 0; i < iterations; ++i) {
            const { a, b, x } = construct();
            expect([a, b, x]).toEqual([1, 2, 3]);
            expect(log).toEqual(["a", "b", "parameter", "body"]);
        }
    });

    test("private methods, accessors and fields", () => {
        class C {
            #list = [];
            #secret = this.#twice(2);
            #twice(x) {
                return 2 * x;
            }
            get #length() {
                return this.#list.length;
            }
            add = value => {
                this.#list.push(value);
                return this;
            };
            read() {
                return [this.#secret, this.#length, this.#list];
            }
        }
        function construct(i) {
            return new C().add(i).add(1).read();
        }
        for (let i = 0; i < iterations; ++i) expect(construct(i)).toEqual([4, 2, [i, 1]]);
    });

    test("an initializer throws", () => {
        let fail = false;
        let last;
        class C {
            a = 1;
            b = ((last = this), check());
            c = 3;
        }
        function check() {
            if (fail) throw new Error("no b");
            return 2;
        }
        function construct() {
            try {
                return new C();
            } catch (error) {
                return error.message;
            }
        }
        for (let i = 0; i < iterations; ++i) {
            fail = i % 10 === 9;
            const result = construct();
            if (fail) {
                expect(result).toBe("no b");
                expect(Object.keys(last)).toEqual(["a"]);
            } else {
                expect({ ...result }).toEqual({ a: 1, b: 2, c: 3 });
            }
        }
    });

    test("exits in an initializer continue with the next fields", () => {
        let source = { value: 1 };
        class C {
            before = [0];
            a = source.value + 1;
            between = "between";
            b = [this.a];
            after = 5;
        }
        function construct() {
            return new C();
        }
        for (let i = 0; i < iterations; ++i) {
            expect({ ...construct() }).toEqual({ before: [0], a: 2, between: "between", b: [2], after: 5 });
        }
        for (const [value, result] of [
            ["x", "x1"],
            [1.5, 2.5],
            [undefined, NaN],
        ]) {
            source = { other: 0, value };
            for (let i = 0; i < 3; ++i) {
                const object = construct();
                expect(Object.keys(object)).toEqual(["before", "a", "between", "b", "after"]);
                expect(object.a).toBe(result);
                expect(object.b[0]).toBe(result);
                expect(object.after).toBe(5);
            }
        }
    });

    test("initializers that change the object", () => {
        let action = () => {};
        class C {
            a = 1;
            b = (action(this), 2);
            c = 3;
        }
        function construct() {
            return new C();
        }
        for (let i = 0; i < iterations; ++i) expect(Object.keys(construct())).toEqual(["a", "b", "c"]);

        action = object => {
            object.extra = true;
        };
        for (let i = 0; i < 5; ++i) expect(Object.keys(construct())).toEqual(["a", "extra", "b", "c"]);
        action = object => {
            object.c = 7;
        };
        for (let i = 0; i < 5; ++i) {
            const object = construct();
            expect(Object.keys(object)).toEqual(["a", "c", "b"]);
            expect(object.c).toBe(3);
        }
        action = object => {
            delete object.a;
        };
        for (let i = 0; i < 5; ++i) expect(Object.keys(construct())).toEqual(["b", "c"]);
        const prototype = {};
        action = object => {
            Object.setPrototypeOf(object, prototype);
        };
        for (let i = 0; i < 5; ++i) expect(Object.getPrototypeOf(construct())).toBe(prototype);
        action = object => {
            Object.preventExtensions(object);
        };
        for (let i = 0; i < 5; ++i) expect(construct).toThrow(TypeError);
        action = () => {};
        for (let i = 0; i < 5; ++i) expect({ ...construct() }).toEqual({ a: 1, b: 2, c: 3 });
    });

    test("computed names, equal names, indices and symbols", () => {
        const symbol = Symbol("symbol");
        const name = "computed";
        class C {
            [name] = [name];
            [symbol] = this[name];
            0 = "zero";
            twice = [1];
            twice = [2];
        }
        function construct() {
            return new C();
        }
        for (let i = 0; i < iterations; ++i) {
            const object = construct();
            expect(Reflect.ownKeys(object)).toEqual(["0", "computed", "twice", symbol]);
            expect(object[symbol]).toBe(object.computed);
            expect(object[0]).toBe("zero");
            expect(object.twice).toEqual([2]);
        }
    });

    test("names of anonymous functions", () => {
        class C {
            arrow = () => {};
            #hidden = function () {};
            Class = class {};
            names() {
                return [this.arrow.name, this.#hidden.name, this.Class.name];
            }
        }
        function construct() {
            return new C().names();
        }
        for (let i = 0; i < iterations; ++i) expect(construct()).toEqual(["arrow", "#hidden", "Class"]);
    });

    test("constructs nested in initializers", () => {
        class Inner {
            list = [1];
            twice = [this.list, this.list];
        }
        class Outer {
            first = new Inner();
            second = new Inner();
            count = this.first.twice.length + this.second.list.length;
        }
        class Node {
            static depth = 0;
            child = Node.depth++ < 5 ? new Node() : null;
            depth = (this.child?.depth ?? 0) + 1;
        }
        function construct() {
            Node.depth = 0;
            return [new Outer().count, new Node().depth];
        }
        for (let i = 0; i < iterations; ++i) expect(construct()).toEqual([3, 6]);
    });

    test("subclasses", () => {
        class Base {
            list = [this.constructor.name];
            size = 1;
        }
        class Derived extends Base {
            own = [this.size];
            text = "text";
        }
        class Last extends Derived {
            constructor(x) {
                super();
                this.x = x;
            }
            size = [2];
        }
        function construct(i) {
            return [new Derived(), new Last(i)];
        }
        for (let i = 0; i < iterations; ++i) {
            const [derived, last] = construct(i);
            expect({ ...derived }).toEqual({ list: ["Derived"], size: 1, own: [1], text: "text" });
            expect({ ...last }).toEqual({ list: ["Last"], size: [2], own: [1], text: "text", x: i });
        }
    });

    test("classes evaluated several times", () => {
        function make(value) {
            return class {
                a = [value];
                b = value;
            };
        }
        const classes = [make(1), make(2), make(3)];
        function construct(C) {
            return new C();
        }
        for (let i = 0; i < iterations; ++i) {
            for (let j = 0; j < classes.length; ++j) {
                const object = construct(classes[j]);
                expect(object.a).toEqual([j + 1]);
                expect(object.b).toBe(j + 1);
            }
        }
    });

    test("many fields", () => {
        const count = 150;
        let source = "return class { ";
        for (let i = 0; i < count; ++i) source += i % 3 ? `f${i} = ${i}; ` : `f${i} = [${i}]; `;
        const C = new Function(source + "}")();
        function construct() {
            return new C();
        }
        for (let i = 0; i < iterations; ++i) {
            const object = construct();
            expect(Object.keys(object).length).toBe(count);
            expect(object.f1).toBe(1);
            expect(object.f147).toEqual([147]);
            expect(object.f149).toBe(149);
        }
    });

    test("objects stay reachable while their fields are initialized", () => {
        let count = 0;
        class C {
            a = { value: [count] };
            b = (++count % 500 === 0 && gc(), `${count}!`);
            c = [this.a, this.b];
        }
        const kept = [];
        for (let i = 0; i < 3000; ++i) kept.push(new C());
        for (let i = 0; i < kept.length; i += 77) {
            expect(kept[i].a.value[0]).toBe(i);
            expect(kept[i].c[0]).toBe(kept[i].a);
            expect(kept[i].c[1]).toBe(`${i + 1}!`);
        }
    });
});

test("an inlined getter of a property named length runs a slow path", () => {
    const object = {
        list: [1, 2],
        get length() {
            return this.list.concat([3]).length;
        },
    };
    function sum() {
        let result = 0;
        for (let i = 0; i < 10; ++i) result += object.length;
        return result;
    }
    for (let i = 0; i < iterations; ++i) expect(sum()).toBe(30);
});
