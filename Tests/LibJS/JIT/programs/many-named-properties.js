// Instances with more named properties than most objects have: properties added in constructors, branches of the
// shapes, changes that end the sharing, and reads and writes of all of them in compiled code.

function makeConstructor(count) {
    const body = [];
    for (let i = 0; i < count; i++)
        body.push(`this.p${i} = base + ${i};`);
    const Constructor = new Function("base", body.join("\n"));
    const reads = [];
    for (let i = 0; i < count; i += 7)
        reads.push(`this.p${i}`);
    Constructor.prototype.sum = new Function(`return ${reads.join(" + ")};`);
    Constructor.prototype.step = new Function(`this.p1 = (this.p${count - 1} + this.p3) | 0; this.late = this.p1; return this.p1;`);
    return Constructor;
}

const results = [];
for (const count of [60, 64, 65, 130, 300, 511, 512, 520]) {
    const Constructor = makeConstructor(count);
    let sum = 0;
    const kept = [];
    for (let k = 0; k < 60; k++) {
        const object = new Constructor(k);
        if (k % 20 === 19)
            kept.push(object);
        for (let i = 0; i < 60; i++)
            sum = (sum + object.step() + object.sum()) | 0;
        if (k % 15 === 3)
            delete object["p" + (count >> 1)];
        if (k % 15 === 5)
            object["computed" + k] = k;
        if (k % 15 === 7)
            Object.defineProperty(object, "p2", { get: () => 42 });
        if (k % 15 === 9)
            Object.freeze(object);
        sum = (sum + (object.sum() | 0) + (object.p2 | 0)) | 0;
    }
    results.push([count, sum, kept.map(object => Object.keys(object).length + ":" + object.sum()).join(";")].join());
}
print(results.join("\n"));
