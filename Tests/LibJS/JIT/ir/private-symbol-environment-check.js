// Private accesses in a function whose private environment the snapshot knows
// check the frame's environment instead of resolving the private name.

class Point {
    #x = 1;
    #y = 2;
    sum() {
        return this.#x + this.#y;
    }
}
const point = new Point();
jit.prepare(point.sum);
for (let i = 0; i < 10; ++i) point.sum();
jit.compile(point.sum);

// CHECK-FUNCTION: sum
// CHECK-PASS: graph building
// CHECK: CheckPointer
// CHECK-NOT: ResolvePrivateSymbol
