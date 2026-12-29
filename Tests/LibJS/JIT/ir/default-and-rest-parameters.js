// A default parameter value is stored to its argument slot before a suspension, which resumes from the frame. The frame
// is initialized right before the suspension, after the store: it leaves the arguments as they are.
// The script is strict: functions with a legacy `arguments` property store the value where they assign it instead.

"use strict";

async function defaultAcrossAwait(a, b = a + 1) {
    await a;
    return a + b;
}
jit.prepare(defaultAcrossAwait);
for (let k = 0; k < 10; ++k) defaultAcrossAwait(k);
jit.compile(defaultAcrossAwait);

// CHECK-FUNCTION: defaultAcrossAwait
// CHECK-PASS: frame initialization
// CHECK: StoreSlot a1
// CHECK-NEXT: InitializeFrame
// CHECK-NEXT: Suspend

// The array of a rest parameter comes from the passed arguments, not from a slow path that reads the frame, so the
// default value stays out of the frame.
function withDefault(a, b = a + 1, ...rest) {
    return a + b + rest.length;
}
jit.prepare(withDefault);
for (let k = 0; k < 10; ++k) withDefault(k);
jit.compile(withDefault);

// CHECK-FUNCTION: withDefault
// CHECK-PASS: frame initialization
// CHECK-NOT: StoreSlot
// CHECK: InitializeFrame
// CHECK-NEXT: SliceArguments
// CHECK-NOT: CreateRestParams
