test("code units of constant strings", () => {
    expect("abc"[0]).toBe("a");
    expect("abc"[-0]).toBe("a");
    expect("abc"[2]).toBe("c");
    expect("\\\\"[0]).toBe("\\");
    expect(("a" + "bc" + "\\\\"[0])[3]).toBe("\\");
    expect("\u{1f600}"[0]).toBe("\ud83d");
    expect("\u{1f600}"[1]).toBe("\ude00");
});

test("indices that are not code units of the string", () => {
    expect("abc"[3]).toBeUndefined();
    expect("abc"[-1]).toBeUndefined();
    expect("abc"[1.5]).toBeUndefined();
    expect("abc"[NaN]).toBeUndefined();
    expect(""[0]).toBeUndefined();

    String.prototype[3] = "from the prototype";
    try {
        expect("abc"[3]).toBe("from the prototype");
    } finally {
        delete String.prototype[3];
    }
});

test("writing to a code unit still throws", () => {
    expect(() => {
        "use strict";
        "abc"[0] = "x";
    }).toThrow(TypeError);
});
