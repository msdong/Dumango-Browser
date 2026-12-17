// Object spread, rest and calls with spread arguments in hot loops, with shapes that change midway.

function Point(x, y) {
    this.x = x;
    this.y = y;
}
const withGetter = {
    count: 0,
    get x() {
        return ++this.count;
    },
};

function copies(sources, n) {
    let hash = 0;
    const note = object => {
        for (const key in object)
            hash = (Math.imul(hash, 31) + key.length + (object[key] | 0)) | 0;
    };
    for (let i = 0; i < n; i++) {
        const source = sources[(i * sources.length / n) | 0];
        note({ first: i, ...source });
        note({ ...source, x: i, last: 1 });
        note({ x: 0, ...source, ...sources[0] });
        const { x, ...rest } = source;
        note(rest);
    }
    return hash;
}
const sources = [{ x: 1, y: 2 }, new Point(3, 4), { y: 1, x: 2, z: 3 }, withGetter, [5, 6], Object.freeze({ x: 9 }), null ?? {}];
print(copies(sources, 7000));
print(withGetter.count);

function sum(a, b, c) {
    return a + b * 2 + (c ?? 100);
}
function calls(n) {
    let total = 0;
    const lists = [[1, 2, 3], [1, 2], [1.5, 2.5, 3.5, 4], new Set([4, 5, 6]), [1, , 3]];
    for (let i = 0; i < n; i++) {
        const list = lists[(i * lists.length / n) | 0];
        total += sum(...list) || 0;
        total += sum(i & 3, ...list) || 0;
        total += new Point(...list).x;
        total += Math.max(...list, 2) || 0;
        total += list.forEach.call.length;
    }
    return total;
}
print(calls(7000));
