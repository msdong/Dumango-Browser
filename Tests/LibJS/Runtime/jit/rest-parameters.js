// JIT code creates the array of a rest parameter from the arguments of the
// frame, and in an inlined callee from the values the call passes. These tests
// run every function many times, so that with a low JIT threshold they are
// compiled.

const iterations = 100;

describe("rest parameters in JIT code", () => {
    test("too few, exactly enough and more arguments", () => {
        function rest(a, b, ...values) {
            return values;
        }
        function call(i) {
            return [rest(), rest(i), rest(i, 1), rest(i, 1, 2), rest(i, 1, 2, i, undefined)];
        }
        for (let i = 0; i < iterations; ++i) {
            expect(call(i)).toEqual([[], [], [], [2], [2, i, undefined]]);
        }
        expect(call(1).every(Array.isArray)).toBeTrue();
        expect(rest.length).toBe(2);
    });

    test("every call creates its own array", () => {
        function rest(...values) {
            return values;
        }
        function call(i) {
            const first = rest(i, 1);
            const second = rest(i, 1);
            first.push(2);
            first[0] = -1;
            return [first !== second, first, second];
        }
        for (let i = 0; i < iterations; ++i) {
            expect(call(i)).toEqual([true, [-1, 1, 2], [i, 1]]);
        }
        expect(Object.getOwnPropertyDescriptor(rest(1), 0)).toEqual({
            value: 1,
            writable: true,
            enumerable: true,
            configurable: true,
        });
        expect(Object.getPrototypeOf(rest())).toBe(Array.prototype);
    });

    test("assignments to other parameters and to the rest parameter", () => {
        function assigns(a, ...values) {
            a = values.length;
            const before = values;
            values = a + 10;
            return [a, before, values];
        }
        function call(i) {
            return assigns(i, i + 1, i + 2);
        }
        for (let i = 0; i < iterations; ++i) {
            expect(call(i)).toEqual([2, [i + 1, i + 2], 12]);
        }
    });

    test("default values and destructuring", () => {
        function defaults(a, b = a + 1, ...values) {
            return [a, b, values];
        }
        function destructures(a, ...[first, second = 7, ...others]) {
            return [a, first, second, others];
        }
        function call(i) {
            return [
                defaults(i),
                defaults(i, undefined, 5),
                defaults(i, 2, 3, 4),
                destructures(i),
                destructures(i, 1, undefined, 3, 4),
            ];
        }
        for (let i = 0; i < iterations; ++i) {
            expect(call(i)).toEqual([
                [i, i + 1, []],
                [i, i + 1, [5]],
                [i, 2, [3, 4]],
                [i, undefined, 7, []],
                [i, 1, 7, [3, 4]],
            ]);
        }
    });

    test("rest parameters captured by closures", () => {
        function captures(a, ...values) {
            return () => {
                values.push(a);
                return values;
            };
        }
        for (let i = 0; i < iterations; ++i) {
            const closure = captures(i, 1, 2);
            closure();
            expect(closure()).toEqual([1, 2, i, i]);
        }
    });

    test("forwarding with spread, apply and call", () => {
        function sum(a, b, c = 0) {
            return this.base + a + b + c;
        }
        const receiver = { base: 100, sum };
        function spreads(...values) {
            return receiver.sum(...values);
        }
        function applies(self, ...values) {
            return sum.apply(self, values);
        }
        function shifts(...values) {
            const self = values.shift();
            return sum.call(self, ...values);
        }
        for (let i = 0; i < iterations; ++i) {
            expect(spreads(i, 1)).toBe(101 + i);
            expect(spreads(i, 1, 2)).toBe(103 + i);
            expect(applies(receiver, i, 1, 2)).toBe(103 + i);
            expect(shifts(receiver, i, 1, 2)).toBe(103 + i);
        }
    });

    test("together with the arguments object", () => {
        function both(a, ...values) {
            return [arguments.length, arguments[1], values];
        }
        function call(i) {
            return [both(i), both(i, 1, 2)];
        }
        for (let i = 0; i < iterations; ++i) {
            expect(call(i)).toEqual([
                [1, undefined, []],
                [3, 1, [1, 2]],
            ]);
        }
    });

    test("constructors, methods and arrow functions", () => {
        class Base {
            constructor(...values) {
                this.values = values;
            }
            method(a, ...values) {
                return [this.values, a, values];
            }
        }
        class Derived extends Base {
            constructor(first, ...values) {
                super(...values, first);
            }
        }
        const arrow = (...values) => values.length;
        function call(i) {
            return [new Base(i, 1).method(2, 3), new Derived(i, 1, 2).values, arrow(i, i, i)];
        }
        for (let i = 0; i < iterations; ++i) {
            expect(call(i)).toEqual([[[i, 1], 2, [3]], [1, 2, i], 3]);
        }
    });

    test("exits with the rest array live", () => {
        function exits(flag, ...values) {
            const length = values.length;
            values[0] = 9;
            if (flag) {
                // Never ran while the function warmed up, so compiled code
                // exits here, and the interpreter returns the array.
                const property = flag.property;
                return values;
            }
            return length;
        }
        function call(flag, i) {
            return exits(flag, i, 2, 3);
        }
        for (let i = 0; i < iterations; ++i) expect(call(0, i)).toBe(3);
        expect(call(1, 5)).toEqual([9, 2, 3]);
    });

    test("exceptions in a function with a rest parameter", () => {
        function throws(limit, ...values) {
            if (values.length > limit) throw new Error(values.join());
            return values;
        }
        function call(i) {
            let message = "";
            try {
                throws(1, i);
                throws(1, i, 2);
            } catch (error) {
                message = error.message;
            }
            return message;
        }
        for (let i = 0; i < iterations; ++i) expect(call(i)).toBe(`${i},2`);
    });

    test("loops, generators and async functions", () => {
        function sum(...values) {
            let total = 0;
            for (let round = 0; round < 50; ++round) {
                for (const value of values) total += value;
            }
            return total;
        }
        function* yields(a, ...values) {
            yield a;
            yield* values;
        }
        for (let i = 0; i < iterations; ++i) {
            expect(sum(i, 1, 2)).toBe(50 * (i + 3));
            expect([...yields(i, 1, 2)]).toEqual([i, 1, 2]);
        }
    });

    test("values that stay reachable only through the rest array", () => {
        function rest(...values) {
            return values;
        }
        const kept = [];
        for (let i = 0; i < 3000; ++i) kept.push(rest({ i }, [i], `${i}!`));
        gc();
        for (let i = 0; i < kept.length; i += 100) {
            expect(kept[i]).toEqual([{ i }, [i], `${i}!`]);
        }
    });

    test("many arguments", () => {
        function rest(a, ...values) {
            return values;
        }
        const many = Array.from({ length: 5000 }, (_, index) => index);
        for (let i = 0; i < iterations; ++i) {
            const values = rest(...many);
            expect(values.length).toBe(4999);
            expect(values[0]).toBe(1);
            expect(values[4998]).toBe(4999);
        }
    });

    test("setters on Array.prototype do not run", () => {
        function rest(...values) {
            return values;
        }
        for (let i = 0; i < iterations; ++i) expect(rest(i)).toEqual([i]);
        let ran = false;
        Object.defineProperty(Array.prototype, "0", {
            configurable: true,
            get: () => "inherited",
            set() {
                ran = true;
            },
        });
        try {
            for (let i = 0; i < iterations; ++i) {
                const values = rest(i);
                if (values[0] !== i || !Object.hasOwn(values, 0)) throw new Error("not an own property");
                if (rest()[0] !== "inherited") throw new Error("not inherited");
            }
        } finally {
            delete Array.prototype[0];
        }
        expect(ran).toBeFalse();
    });
});
