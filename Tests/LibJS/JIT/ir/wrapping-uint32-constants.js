// ToInt32 of sums of int32 values and integer constants up to 2^32 in
// magnitude is wrapping int32 arithmetic, like the golden-ratio step of a hash.

function mix(h, i) {
    return ((h ^ 0) + 0x9e3779b9 + (i ^ 0)) | 0;
}
jit.prepare(mix);
for (let i = 0; i < 10; ++i) mix((i * 1000003) | 0, i);
jit.compile(mix);

// CHECK-FUNCTION: mix
// CHECK-PASS: dead code elimination
// CHECK: Int32WrappingAdd
// CHECK: Int32WrappingAdd
