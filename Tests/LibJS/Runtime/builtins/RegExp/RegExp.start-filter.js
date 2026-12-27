// Once a pattern has searched enough text, searches skip positions whose next characters cannot start a match. A sticky
// regular expression only ever looks at one position, so trying it at each of them finds what a search has to find.

const patterns = [
    "agggtaaa|tttaccct",
    "[cgt]gg|tt[acg]",
    "a[^c]?t|g{2,3}c",
    "(?:ab|a)*c",
    "(a|b)\\1c",
    "x*",
    "a*?ct",
    "(?=ag)a.t",
    "(?<=c)a[gt]+",
    "(?<!c)a[gt]+",
    "(?!at)a\\w",
    "\\bca|ta\\b",
    "(?:^|c)ag",
    "(?:c|t)a$",
    "(?:a{3}|c{2,}?)t",
    "(?:(?:a|(c))\\1){2}t",
    "(?<n>a|c)(?:t|\\k<n>)g",
    "\\u00e4c|[^\\u0000-\\u00ff]a",
    "[^acgt]",
    "(?:)|a",
    "(?i:A)c",
    "(?-i:A)c|gt",
    "t(?:a|$)",
    "(?:c|\\ud83d\\ude00)a",
    ".\\s|\\p{Lu}a",
    "^[ac]t",
    "\\u212ag|sa",
];
const flagSets = ["", "i", "m", "s", "u", "iu", "v", "iv"];

const alphabet = ["a", "c", "g", "t", "a", "c", "g", "t", "b", "A", "C", " ", "\n"];
const wideAlphabet = [...alphabet, "\u00e4", "\u00c4", "\u0416", "\u212a", "k", "S", "\u017f", "\ud83d", "\ude00"];

let state = 0x2545f491;
function randomText(length, characters) {
    let text = "";
    for (let i = 0; i < length; ++i) {
        state ^= state << 13;
        state ^= state >>> 17;
        state ^= state << 5;
        text += characters[(state >>> 8) % characters.length];
    }
    return text;
}

const texts = [""];
for (let i = 0; i < 40; ++i) {
    texts.push(randomText(1 + (i % 25), alphabet));
    texts.push(randomText(1 + (i % 25), wideAlphabet));
}

function findWithSticky(sticky, text) {
    for (let position = 0; position <= text.length; ++position) {
        sticky.lastIndex = position;
        const match = sticky.exec(text);
        // NB: In Unicode mode, a match does not start in the middle of a surrogate pair, but before it.
        if (match) return [match.index, ...match];
    }
    return null;
}

function compile(pattern, flags) {
    try {
        return new RegExp(pattern, flags);
    } catch (error) {
        expect(error).toBeInstanceOf(SyntaxError);
        return null;
    }
}

for (const flags of flagSets) {
    test(`searches find every match with flags "${flags}"`, () => {
        const wrong = [];
        for (const pattern of patterns) {
            const search = compile(pattern, flags);
            if (!search) continue;
            const sticky = new RegExp(pattern, flags + "y");
            const global = new RegExp(pattern, flags + "g");
            search.test(" ".repeat(4096));
            global.test(" ".repeat(4096));
            global.lastIndex = 0;

            for (const text of texts) {
                const match = search.exec(text);
                const found = JSON.stringify(match && [match.index, ...match]);
                const expected = JSON.stringify(findWithSticky(sticky, text));
                if (found !== expected) wrong.push([pattern, text, found, expected]);

                const pieces = [];
                global.lastIndex = 0;
                for (let found; (found = global.exec(text)); ) {
                    pieces.push(found[0]);
                    if (found[0] === "") {
                        const isPair = global.unicode || global.unicodeSets ? text.codePointAt(global.lastIndex) > 0xffff : false;
                        global.lastIndex += isPair ? 2 : 1;
                    }
                }
                const all = JSON.stringify(text.match(global) ?? []);
                if (all !== JSON.stringify(pieces)) wrong.push([pattern, text, all, pieces]);
            }
        }
        expect(wrong).toEqual([]);
    });
}
