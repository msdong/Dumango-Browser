// Constructors define private and public fields with literal and computed initializers on the objects they create,
// in order, also when an initializer changes the object or throws, and on objects that a parent constructor returned.
let log = [];
class Point {
    #x = 0;
    #y = 0;
    label = "point";
    z;
    constructor(x, y) {
        this.#x = x;
        this.#y = y;
    }
    static sum(point) {
        return point.#x + point.#y;
    }
}
let sum = 0;
for (let i = 0; i < 3000; i++) sum += Point.sum(new Point(i, 1));
const point = new Point(1, 2);
print(sum, JSON.stringify(point), Reflect.ownKeys(point).join(), Object.getOwnPropertySymbols(point).length);

const defaultValue = { name: "default" };
class Computed {
    static #shared = defaultValue;
    first = (log.push(Object.keys(this).join()), 1);
    #second = Computed.#shared;
    third = this.first + 1;
    static second(object) {
        return object.#second;
    }
}
for (let i = 0; i < 3000; i++) {
    const object = new Computed();
    if (Computed.second(object) !== defaultValue || object.third !== 2) print("wrong field values");
}
print(log.length, log[0], log[2999]);

class Changing {
    a = 1;
    b = ((this.extra = 5), 2);
    c = 3;
}
for (let i = 0; i < 3; i++) print(JSON.stringify(new Changing()));

let counter = 0;
class Throwing {
    a = 1;
    b = (() => {
        if (++counter % 3 === 0) throw new Error("boom " + counter);
        return counter;
    })();
}
for (let i = 0; i < 9; i++) {
    try {
        print(JSON.stringify(new Throwing()));
    } catch (error) {
        print(error.message);
    }
}

class Base {
    constructor(object) {
        return object;
    }
}
class Stamp extends Base {
    #stamp = 42;
    tag = "stamped";
    static stamp(object) {
        return object.#stamp;
    }
}
const plain = {};
new Stamp(plain);
print(Stamp.stamp(plain), plain.tag);
try {
    new Stamp(plain);
    print("no TypeError");
} catch (error) {
    print("stamped twice", error.constructor.name);
}
const frozen = Object.freeze({});
try {
    new Stamp(frozen);
} catch (error) {
    print("frozen", error.constructor.name, Stamp.stamp(frozen));
}
class Duplicate {
    a = 1;
    a = 2;
}
for (let i = 0; i < 3; i++) print(JSON.stringify(new Duplicate()));
class ArrayChild extends Array {
    #length = 3;
    field = 1;
    static length(object) {
        return object.#length;
    }
}
for (let i = 0; i < 3; i++) {
    const array = new ArrayChild();
    print(Array.isArray(array), array.field, ArrayChild.length(array));
}
const constructed = Reflect.construct(Point, [3, 4], Object);
print(Point.sum(constructed), Object.getPrototypeOf(constructed) === Object.prototype);
