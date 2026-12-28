// The matcher reads the input by characters for patterns with the u or v flag; Latin-1 strings have no surrogate pairs.

const pair = "\u{1f0a1}";
const high = "\ud83c";
const low = "\udca1";

for (const flag of ["u", "v"]) {
    const regexp = (source, flags = "") => new RegExp(source, flags + flag);

    describe(`flag ${flag}`, () => {
        test("a surrogate pair is one character", () => {
            expect(regexp("^.$").test(pair)).toBeTrue();
            expect(regexp("^[^a]$").test(pair)).toBeTrue();
            expect(regexp("^\\W{2}$").test(pair + pair)).toBeTrue();
            expect(regexp("^\\W{2}$").test(pair)).toBeFalse();
            expect(regexp("^[\\u{1f0a0}-\\u{1f0af}]+$").test(pair.repeat(5))).toBeTrue();
            expect(regexp(".*", "s").exec(`a\n${pair}`)[0]).toBe(`a\n${pair}`);
        });

        test("no match starts or ends between the halves of a pair", () => {
            expect(regexp("\\udca1").test(pair)).toBeFalse();
            expect(regexp("\\ud83c").test(pair)).toBeFalse();
            expect(regexp("[^a]", "g")[Symbol.match](pair + "b")).toEqual([pair, "b"]);
        });

        test("lone surrogates are characters", () => {
            expect(regexp("^.$").test(high)).toBeTrue();
            expect(regexp("^.$").test(low)).toBeTrue();
            expect(regexp("^..$").test(low + high)).toBeTrue();
            expect(regexp("\\ud83c+").exec(`a${high}${high}b`)[0]).toBe(high + high);
        });

        test("loops give back whole characters", () => {
            const text = pair.repeat(4);
            expect(regexp("^(.+)(.)$").exec(text)[2]).toBe(pair);
            expect(regexp("^(.{2,})(.{2})$").exec(text)[1]).toBe(pair + pair);
            expect(regexp("^(.{3,})(.{2})$").test(text)).toBeFalse();
            expect(regexp("^(.+?)(.)$").exec(text)[1]).toBe(pair.repeat(3));
            expect(regexp("^(.*)\\u{1f0a1}$").exec(text)[1]).toBe(pair.repeat(3));
        });

        test("alternatives that start with loops, classes and characters", () => {
            const tokens = regexp("[\\p{L}_]+|\\d+(?:\\.\\d+)?|\\s+|(?:[^\\p{L}\\d\\s])", "g");
            expect("aé_1 12.5 +x".match(tokens)).toEqual(["aé_", "1", " ", "12.5", " ", "+", "x"]);
            expect(`aé${pair}12λ`.match(tokens)).toEqual(["aé", pair, "12", "λ"]);
        });

        test("ignore case folds by code points", () => {
            expect(regexp("^\\u{10400}+$", "i").test("\u{10428}\u{10400}")).toBeTrue();
            expect(regexp("^[a-z]+$", "i").test("\u212a")).toBeTrue();
            expect(regexp("^\\u212a+$", "i").test("kK")).toBeTrue();
            expect(regexp("^(?:\\w|x)+$", "i").test("\u017f")).toBeTrue();
            expect(regexp("^\\u017f|b$", "i").test("s")).toBeTrue();
        });

        test("modifiers and lookarounds", () => {
            expect(regexp("^(?i:k)b$").test("Kb")).toBeTrue();
            expect(regexp("^(?i:k)b$").test("\u212ab")).toBeTrue();
            expect(regexp("^(?i:k)b$").test("KB")).toBeFalse();
            expect(regexp("(?<=^.)a").exec(`${pair}a`).index).toBe(2);
            expect(regexp("(?=(.))\\1b").exec(`${pair}b`)[1]).toBe(pair);
        });
    });
}
