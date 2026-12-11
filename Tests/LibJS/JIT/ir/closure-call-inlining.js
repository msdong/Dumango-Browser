// A site that calls many closures of one function inlines that function behind
// a check that the callee is a closure of it.

const handlers = [];
for (let i = 0; i < 8; ++i) handlers.push(point => point.x + i);

function dispatch(index, point) {
    return handlers[index](point);
}
jit.prepare(dispatch);
for (let i = 0; i < 16; ++i) dispatch(i & 7, { x: i });
jit.compile(dispatch);

// CHECK-FUNCTION: dispatch
// CHECK-PASS: dead code elimination
// CHECK: CheckClosure
// CHECK-NOT: Call
