// Calls with spread arguments, repeated so that compiled code makes them.

function repeat(callback) {
    for (let i = 0; i < 200; ++i) callback(i);
}

function list(...values) {
    return values.join();
}

test("kinds of callees", () => {
    class Point {
        constructor(x, y) {
            this.x = x;
            this.y = y;
        }
        sum(...more) {
            return more.reduce((sum, value) => sum + value, this.x + this.y);
        }
    }
    const bound = list.bind(null, "bound");
    const proxy = new Proxy(list, {});
    repeat(i => {
        const values = [i, 2];
        expect(list(...values)).toBe(`${i},2`);
        expect(list(0, ...values)).toBe(`0,${i},2`);
        expect(list(...values, 3, ...values)).toBe(`${i},2,3,${i},2`);
        expect(list(...[])).toBe("");
        expect(new Point(...values).sum(...values)).toBe(2 * i + 4);
        expect(Math.max(...values, -1)).toBe(Math.max(i, 2));
        expect(bound(...values)).toBe(`bound,${i},2`);
        expect(proxy(...values)).toBe(`${i},2`);
        expect(list.call(...values)).toBe("2");
        expect(Reflect.construct(Point, values).x).toBe(i);
    });
});

test("holes and other iterables", () => {
    repeat(i => {
        expect(list(...[1, , 3])).toBe("1,,3");
        expect(list(...new Set([i, "x"]))).toBe(`${i},x`);
        expect(list(..."ab")).toBe("a,b");
        expect(
            list(
                ...(function* () {
                    yield i;
                })()
            )
        ).toBe(`${i}`);
    });
});

test("long argument lists", () => {
    const values = Array.from({ length: 1000 }, (_, index) => index);
    repeat(() => {
        expect(Math.max(...values)).toBe(999);
        expect((() => (function () { return arguments.length; })(...values))()).toBe(1000);
    });
});

test("errors", () => {
    const notCallable = {};
    repeat(i => {
        expect(() => notCallable(...[1])).toThrow(TypeError);
        expect(() => new (() => {})(...[1])).toThrow(TypeError);
        expect(() => class {}(...[1])).toThrow(TypeError);
        expect(() =>
            (value => {
                throw new RangeError(value);
            })(...[i])
        ).toThrowWithMessage(RangeError, `${i}`);
    });
});

test("changing the array in the callee", () => {
    const values = [1, 2, 3];
    const change = (a, b, c) => {
        values.length = 0;
        values.push(4, 5, 6);
        return `${a},${b},${c}`;
    };
    expect(change(...values)).toBe("1,2,3");
    expect(change(...values)).toBe("4,5,6");
});
