// Getters and setters that are native functions are called directly in inlined callees too, without the frames of the
// inlined calls.

const object = {};
function descriptionOf(symbol) {
    return symbol.description;
}
function getter(symbol, n) {
    let length = 0;
    for (let i = 0; i < n; i++) length += descriptionOf(symbol).length;
    return length;
}
function setPrototype(object, prototype) {
    object.__proto__ = prototype;
}
function setter(object, prototype, n) {
    for (let i = 0; i < n; i++) setPrototype(object, prototype);
}
const symbol = Object(Symbol("abc"));
const prototype = {};
jit.prepare(descriptionOf);
jit.prepare(getter);
jit.prepare(setPrototype);
jit.prepare(setter);
for (let i = 0; i < 10; ++i) {
    getter(symbol, 10);
    setter(object, prototype, 10);
}
jit.compile(getter);
jit.compile(setter);

// CHECK-FUNCTION: getter
// CHECK-PASS: graph building
// CHECK: CheckAccessorFunction
// CHECK-NEXT: CallNativeAccessor @e1:{{[0-9]+}} without inlined frames ({{[0-9]+}} bytes) Getter

// CHECK-FUNCTION: setter
// CHECK-PASS: graph building
// CHECK: CheckAccessorFunction
// CHECK-NEXT: CallNativeAccessor @e1:{{[0-9]+}} without inlined frames ({{[0-9]+}} bytes) Setter
