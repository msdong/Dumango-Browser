// Native getters and setters that inlined functions run: what they return, the frames they see, and what happens when
// they throw into handlers of the inlined function, of its callers, and of the compiled function.

const results = [];

class Holder {
    constructor(value) {
        this.value = value;
    }
}
const sizeOf = object => object.size;
const twice = object => sizeOf(object) + sizeOf(object);
const descriptionOf = object => object.description;
const prototypeOf = object => object.__proto__;
const setPrototype = (object, prototype) => {
    object.__proto__ = prototype;
    return object;
};
const lengthOf = object => object.byteLength;

function values() {
    const map = new Map([[1, 2], [3, 4]]);
    const symbol = Object(Symbol("description"));
    const buffer = new ArrayBuffer(24);
    const prototype = { inherited: 5 };
    let sum = 0;
    for (let i = 0; i < 6000; i++) {
        sum += twice(map) + lengthOf(buffer) + descriptionOf(symbol).length;
        const object = setPrototype({ own: i }, prototype);
        sum += prototypeOf(object) === prototype ? object.inherited : 1000;
    }
    return sum;
}
results.push(values());

// The receiver has the getter in its prototype chain but is no Map.
const notAMap = Object.create(Map.prototype);
function caughtInside(object) {
    try {
        return object.size;
    } catch (error) {
        return error.name === "TypeError" ? -1 : -2;
    }
}
function caughtByCaller(object) {
    try {
        return 1 + sizeOf(object);
    } catch (error) {
        return error.name === "TypeError" ? -10 : -20;
    } finally {
        results.finallyCount = (results.finallyCount ?? 0) + 1;
    }
}
function throwing(object) {
    let inside = 0;
    let caller = 0;
    let own = 0;
    for (let i = 0; i < 6000; i++) {
        inside += caughtInside(object);
        caller += caughtByCaller(object);
        try {
            own += twice(object);
        } catch (error) {
            own -= 1;
        }
    }
    return [inside, caller, own].join();
}
results.push(throwing(notAMap), results.finallyCount);

// Setting a prototype that would make a cycle throws.
function cycles() {
    const parent = {};
    const child = { __proto__: parent };
    let count = 0;
    for (let i = 0; i < 6000; i++) {
        try {
            setPrototype(parent, child);
            count += 1000000;
        } catch (error) {
            if (error instanceof TypeError)
                count++;
        }
    }
    return count;
}
results.push(cycles());

// The stack of an error from an accessor has the frames of the inlined functions.
function innermost(object) {
    return object.size;
}
function middle(object) {
    return innermost(object) + 1;
}
function outermost(object) {
    let names = "";
    for (let i = 0; i < 6000; i++) {
        try {
            middle(object);
        } catch (error) {
            const stack = error.stack;
            names = ["innermost", "middle", "outermost"].map(name => stack.indexOf(name) >= 0).join();
            const positions = ["innermost", "middle", "outermost"].map(name => stack.indexOf(name));
            names += "," + (positions[0] < positions[1] && positions[1] < positions[2]);
        }
    }
    return names;
}
results.push(outermost(notAMap));

// The receiver changes to one whose accessor is another function.
class Sized {
    get size() {
        return 7;
    }
}
function changing() {
    const map = new Map([[1, 1]]);
    let sum = 0;
    for (let i = 0; i < 9000; i++) {
        const object = i < 4000 ? map : i < 6000 ? new Set([1, 2]) : i < 8000 ? new Sized() : { size: 11 };
        sum += sizeOf(object) + twice(object);
    }
    return sum;
}
results.push(changing());

// Values live across the calls, in the inlined function and around it.
function live(map, a, b, c, d, e) {
    let x = a * 1.5;
    for (let i = 0; i < 6000; i++) {
        const y = x + i;
        const size = sizeOf(map);
        x = y - i + size - 2;
        a = (a + b) | 0;
        b ^= c + size;
        c = (d + i) | 0;
        d = e - size;
    }
    return [x, a, b, c, d, e].join();
}
results.push(live(new Map([[1, 1], [2, 2]]), 1, 2, 3, 4, 5));

print(results.join("\n"));
