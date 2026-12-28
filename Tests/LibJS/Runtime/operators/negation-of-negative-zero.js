// The result of a negation that is an integer is the same value as that integer, also as a key.
// NB: The operands are parameters, so that nothing computes the results ahead of time.
const negate = value => -value;

test("negated -0 is found as 0", () => {
    const zero = negate(-0);
    expect(zero).toBe(0);
    expect(new Set([0]).has(zero)).toBeTrue();
    expect(new Set([zero]).has(0)).toBeTrue();
    expect(new Map([[0, "zero"]]).get(zero)).toBe("zero");
    expect(new Map([[0, "zero"]]).set(zero, "again").size).toBe(1);
});

test("negated 2147483648 is found as -2147483648", () => {
    const minimum = negate(2147483648);
    expect(minimum).toBe(-2147483648);
    expect(new Set([-2147483648]).has(minimum)).toBeTrue();
    expect(new Map([[minimum, "minimum"]]).get(-2147483648)).toBe("minimum");
});

test("other negations", () => {
    expect(Object.is(negate(0), -0)).toBeTrue();
    expect(negate(1.5)).toBe(-1.5);
    expect(negate(-2147483648)).toBe(2147483648);
    expect(new Set([2147483648]).has(negate(-2147483648))).toBeTrue();
    expect(negate(NaN)).toBeNaN();
});
