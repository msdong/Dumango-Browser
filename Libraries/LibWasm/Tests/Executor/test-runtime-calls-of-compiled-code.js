// The runtime calls compiled functions without entering the interpreter. Their traps, exceptions and tail calls of
// functions that run interpreted come back to the runtime's call. Each function is called often enough first that the
// JIT compiles it.
const section = (id, bytes) => [id, bytes.length, ...bytes];
const string = value => [value.length, ...Array.from(value, c => c.charCodeAt(0))];
const body = code => [code.length + 2, 0, ...code, 0x0b];

// Types: 0 (i32, i32) -> i32, 1 (i32) -> i32, 2 (i32) -> (), 3 (i32) -> (i32, i64, f64).
// Functions: 0 div, 1 load, 2 recurse, 3 throws, 4 tail, 5 doubled, 6 multi.
const bytes = new Uint8Array([
    0, 97, 115, 109, 1, 0, 0, 0,
    ...section(1, [4, 0x60, 2, 0x7f, 0x7f, 1, 0x7f, 0x60, 1, 0x7f, 1, 0x7f, 0x60, 1, 0x7f, 0, 0x60, 1, 0x7f, 3, 0x7f, 0x7e, 0x7c]),
    ...section(3, [7, 0, 1, 1, 1, 1, 1, 3]),
    ...section(5, [1, 0, 1]),
    ...section(13, [1, 0, 2]),
    ...section(7, [7, ...string("div"), 0, 0, ...string("load"), 0, 1, ...string("recurse"), 0, 2, ...string("throws"), 0, 3,
        ...string("tail"), 0, 4, ...string("doubled"), 0, 5, ...string("multi"), 0, 6]),
    ...section(10, [7,
        ...body([0x20, 0, 0x20, 1, 0x6d]),
        ...body([0x20, 0, 0x28, 2, 0]),
        ...body([0x20, 0, 0x45, 0x04, 0x7f, 0x41, 0, 0x05, 0x20, 0, 0x41, 1, 0x6b, 0x10, 2, 0x41, 1, 0x6a, 0x0b]),
        ...body([0x20, 0, 0x45, 0x04, 0x40, 0x41, 7, 0x08, 0, 0x0b, 0x20, 0]),
        ...body([0x20, 0, 0x12, 5]),
        ...body([0x20, 0, 0x41, 2, 0x6c]),
        ...body([0x20, 0, 0x20, 0, 0xac, 0x42, 3, 0x7e, 0x20, 0, 0xb7]),
    ]),
]);

const module = parseWebAssemblyModule(bytes);
const call = (name, ...args) => module.invoke(module.getExport(name), ...args);

function warm(name, ...args) {
    for (let i = 0; i < 3000; ++i)
        call(name, ...args);
}

test("compiled functions return their results", () => {
    warm("div", 84, 2);
    expect(call("div", 84, 2)).toBe(42);
    warm("multi", 5);
    // NB: The harness gives an f64 as its bits.
    expect(call("multi", 5)).toEqual([5, 15n, 0x4014000000000000n]);
});

test("traps of compiled functions end the call", () => {
    warm("div", 9, 3);
    expect(() => call("div", 1, 0)).toThrowWithMessage(TypeError, "Execution trapped: integer divide by zero");
    expect(() => call("div", -2147483648, -1)).toThrowWithMessage(TypeError, "Execution trapped: integer overflow");
    expect(call("div", 9, 3)).toBe(3);

    warm("load", 0);
    expect(() => call("load", 65536)).toThrowWithMessage(TypeError, "Execution trapped: Memory access out of bounds");
    expect(call("load", 0)).toBe(0);
});

test("compiled functions that exhaust the stack trap", () => {
    warm("recurse", 20);
    expect(call("recurse", 20)).toBe(20);
    expect(() => call("recurse", 100000000)).toThrowWithMessage(TypeError, "Execution trapped: call stack exhausted");
    expect(call("recurse", 1000)).toBe(1000);
});

test("exceptions that compiled functions do not catch end the call", () => {
    warm("throws", 3);
    expect(() => call("throws", 0)).toThrowWithMessage(TypeError, "Execution trapped: uncaught exception");
    expect(call("throws", 3)).toBe(3);
});

test("tail calls of compiled functions return the callee's results", () => {
    warm("tail", 21);
    expect(call("tail", 21)).toBe(42);
});
