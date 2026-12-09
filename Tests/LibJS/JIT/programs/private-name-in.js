// `#name in object` answered by compiled code from the shapes its cache saw: objects with and without the element, of
// several shapes and of other evaluations of the same class, dictionary objects, proxies and frozen objects must give
// the interpreter's answers, and primitives must still throw TypeErrors.
function makeClass() {
    return class {
        #value = 1;
        #method() {}
        static hasValue(object) {
            return #value in object;
        }
        static hasMethod(object) {
            return #method in object;
        }
    };
}
const A = makeClass();
const B = makeClass();
const a = new A();
const b = new B();
const withExtra = new A();
withExtra.extra = 1;
const dictionary = new A();
for (let i = 0; i < 100; i++) dictionary["p" + i] = i;
for (let i = 0; i < 100; i++) delete dictionary["p" + i];
const frozen = Object.freeze(new A());
const objects = [a, {}, b, withExtra, dictionary, frozen, new Proxy(a, {}), [], function () {}, Object.create(a)];
let counts = [0, 0];
for (let i = 0; i < 5000; i++) {
    const object = objects[i % objects.length];
    if (A.hasValue(object)) counts[0]++;
    if (A.hasMethod(object)) counts[1]++;
}
print("found", counts[0], counts[1]);
let monomorphic = 0;
for (let i = 0; i < 5000; i++) monomorphic += A.hasValue(i % 2 ? a : b) ? 1 : 0;
print("monomorphic", monomorphic);
let errors = 0;
for (const value of [1, "x", null, undefined, Symbol(), 2n, true]) {
    for (let i = 0; i < 50; i++) {
        try {
            A.hasValue(value);
        } catch (error) {
            if (error instanceof TypeError) errors++;
        }
    }
}
print("primitives", errors);
// An object that gains the element after the cache saw it without: the class's constructor returns another object.
class Base {
    constructor(object) {
        return object;
    }
}
class Stamp extends Base {
    #stamp = 1;
    static has(object) {
        return #stamp in object;
    }
}
const late = {};
let before = 0;
for (let i = 0; i < 3000; i++) before += Stamp.has(late) ? 1 : 0;
new Stamp(late);
let after = 0;
for (let i = 0; i < 3000; i++) after += Stamp.has(late) ? 1 : 0;
print("late", before, after);
