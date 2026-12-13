// Copies between typed arrays reached through a getter, with keys that leave the array on both sides, undefined and
// double values, and stores to other objects in between, like the image loops of canvas benchmarks. The getter and
// the element types change midway.

const state = { seed: 1 };

class Image {
    constructor(data) {
        this._data = data;
    }
}
Object.defineProperty(Image.prototype, "data", {
    configurable: true,
    get() {
        return this._data;
    },
});

function copy(image, width) {
    let changed = 0;
    for (let i = 0; i < width * 4; i += 4) {
        if (image.data[i + 3] === 0)
            continue;
        state.seed = (state.seed * 1103515245 + 12345) | 0;
        const from = i + ((state.seed >>> 16) % 3 - 1) * 4;
        image.data[i] = image.data[from];
        image.data[i + 1] = image.data[from + 1] * 1.5;
        image.data[i + 2] = image.data[from + 2] === undefined ? undefined : image.data[from + 2] - 7;
        changed++;
    }
    return changed;
}

function fill(array) {
    for (let i = 0; i < array.length; i++)
        array[i] = (i * 37) % 256;
    return array;
}

const results = [];
let image = new Image(fill(new Uint8ClampedArray(64)));
for (let k = 0; k < 2000; k++) {
    if (k === 1200) {
        Object.defineProperty(Image.prototype, "data", {
            configurable: true,
            get() {
                return this._data.subarray(0);
            },
        });
    }
    if (k === 1600)
        image = new Image(fill(new Int16Array(64)));
    if (k === 1800)
        image = new Image(fill(new Float32Array(64)));
    const changed = copy(image, 16);
    if (k % 199 === 0)
        results.push(changed + ":" + Array.from(image._data).join(","));
}
print(results.join("\n"));
print(state.seed);
