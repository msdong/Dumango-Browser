// Negative integer keys of typed arrays read undefined and store nothing, without looking at the prototype chain, in
// loops whose keys are mostly in bounds.

Object.defineProperty(Uint8ClampedArray.prototype, "-1", {
    get() {
        throw new Error("read from the prototype");
    },
    set(value) {
        throw new Error("stored on the prototype");
    },
});

function readAndStore(array, index) {
    const value = array[index];
    array[index] = 300;
    return value;
}

const array = new Uint8ClampedArray(8);
let undefinedReads = 0;
let sum = 0;
for (let k = 0; k < 3000; k++) {
    const value = readAndStore(array, (k % 10) - 1);
    if (value === undefined)
        undefinedReads++;
    else
        sum += value;
}
print(undefinedReads, sum, array.join(","), Object.keys(array).length);
