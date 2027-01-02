// The engine remembers how the fields of a class change the shape of its instances and repeats it for later ones. An
// initializer that does more than return a value must not make it repeat that as well, or lose the shapes in between.

test("prototype changed by an initializer only once", () => {
    const other = { other: true };
    let changes_prototype = true;
    class C {
        a = 1;
        b = (changes_prototype && Object.setPrototypeOf(this, other), 2);
        c = (gc(), 3);
    }
    const first = new C();
    expect(Object.getPrototypeOf(first)).toBe(other);
    changes_prototype = false;
    for (let i = 0; i < 50; ++i) {
        const object = new C();
        expect(Object.getPrototypeOf(object)).toBe(C.prototype);
        expect(Object.entries(object)).toEqual([
            ["a", 1],
            ["b", 2],
            ["c", 3],
        ]);
    }
});

test("prototype changed by an initializer every time, with collections in between", () => {
    for (let round = 0; round < 20; ++round) {
        class C {
            a = round;
            b = (Object.setPrototypeOf(this, { round }), 2);
            c = (gc(), Array.from({ length: 200 }, (_, i) => ({ ["p" + round + i]: i })), 3);
            d = 4;
        }
        for (let i = 0; i < 3; ++i) {
            const object = new C();
            expect(object.round).toBe(round);
            expect(object.a + object.b + object.c + object.d).toBe(round + 9);
        }
    }
});

test("property removed or added by an initializer only once", () => {
    let changes_properties = true;
    class Removes {
        a = 1;
        b = (changes_properties && (delete this.a, (this.x = 5)), 2);
    }
    class Adds {
        a = 1;
        ["a"] = (changes_properties && (this.x = 5), 2);
    }
    expect(Object.keys(new Removes())).toEqual(["x", "b"]);
    expect(Object.keys(new Adds())).toEqual(["a", "x"]);
    changes_properties = false;
    for (let i = 0; i < 50; ++i) {
        expect(Object.entries(new Removes())).toEqual([
            ["a", 1],
            ["b", 2],
        ]);
        expect(Object.entries(new Adds())).toEqual([["a", 2]]);
    }
});
