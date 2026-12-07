// Private fields and methods read and written by compiled code: the code resolves the private name in the function's
// private environment and checks it against the key its cache saw, so objects of other evaluations of the same class,
// objects without the element and primitives must still throw TypeErrors, and private accessors still run.
function makeClass() {
    return class {
        #value;
        constructor(value) {
            this.#value = value;
        }
        get(object) {
            return object.#value;
        }
        set(object, value) {
            object.#value = value;
        }
        static has(object) {
            return #value in object;
        }
    };
}
const A = makeClass();
const B = makeClass();
const a = new A(1);
const b = new B(2);
let sum = 0;
for (let i = 0; i < 2000; i++) {
    sum += a.get(a);
    a.set(a, i);
}
print("sum", sum);
let errors = 0;
for (let i = 0; i < 2000; i++) {
    try {
        a.get(b);
    } catch (error) {
        if (error instanceof TypeError) errors++;
    }
}
print("other evaluation", errors);
const objects = [a, {}, b, a, 5, null];
let mixed = 0;
for (let i = 0; i < 3000; i++) {
    try {
        mixed += a.get(objects[i % objects.length]);
    } catch (error) {
        mixed += 1000000;
    }
}
print("mixed", mixed);
const classes = [];
for (let i = 0; i < 20; i++) classes.push(makeClass());
let total = 0;
for (let round = 0; round < 200; round++) {
    for (let index = 0; index < classes.length; index++) {
        const C = classes[index];
        const object = new C(round);
        total += object.get(object);
        try {
            object.get(new classes[(index + 1) % classes.length](1));
            total = NaN;
        } catch (error) {
            total += 1;
        }
    }
}
print("classes", total, A.has(a), A.has(b));
class Methods {
    #a = 1;
    #method() {
        return 7 + this.#a;
    }
    get #accessor() {
        return this.#a * 10;
    }
    set #accessor(value) {
        this.#a = value;
    }
    call(object) {
        return object.#method();
    }
    read(object) {
        return object.#accessor;
    }
    write(object, value) {
        object.#accessor = value;
    }
}
const m = new Methods();
let methods = 0;
for (let i = 0; i < 3000; i++) {
    methods += m.call(m) + m.read(m);
    if (i === 1500) m.write(m, 2);
}
print("methods", methods);
for (const receiver of [{}, 1, undefined]) {
    try {
        m.call(receiver);
        print("no TypeError");
    } catch (error) {
        print("brand check", error.constructor.name);
    }
}
