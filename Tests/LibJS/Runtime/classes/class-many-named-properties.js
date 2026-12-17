// Instances that the source code gives more properties than most objects have keep sharing their shapes, until they are
// changed in other ways.

const PROPERTY_COUNT = 200;

function makeConstructor(count, prefix = "p") {
    const body = [];
    for (let i = 0; i < count; ++i) body.push(`this.${prefix}${i} = base + ${i};`);
    return new Function("base", body.join("\n"));
}

function makeClass(count) {
    const body = [];
    for (let i = 0; i < count; ++i) body.push(`f${i} = ${i};`);
    return new Function(`return class { ${body.join("\n")} };`)();
}

function expectProperties(object, base, count = PROPERTY_COUNT) {
    const keys = Object.keys(object);
    expect(keys.length).toBe(count);
    for (let i = 0; i < count; ++i) {
        expect(keys[i]).toBe("p" + i);
        expect(object["p" + i]).toBe(base + i);
    }
}

test("instances have their own values", () => {
    const Constructor = makeConstructor(PROPERTY_COUNT);
    const instances = [0, 1000, 2000].map(base => new Constructor(base));
    instances.forEach((instance, index) => expectProperties(instance, index * 1000));
    instances[1].p150 = "changed";
    expect(instances[0].p150).toBe(150);
    expect(instances[1].p150).toBe("changed");
    expect(instances[2].p150).toBe(2150);
});

test("more properties than transitions are made for", () => {
    const Constructor = makeConstructor(600);
    for (const base of [0, 1000]) expectProperties(new Constructor(base), base, 600);
});

test("deleting and adding again", () => {
    const Constructor = makeConstructor(PROPERTY_COUNT);
    const [deleted, untouched] = [new Constructor(0), new Constructor(1000)];
    delete deleted.p100;
    expect("p100" in deleted).toBeFalse();
    expect(deleted.p99).toBe(99);
    expect(deleted.p101).toBe(101);
    expect(Object.keys(deleted).length).toBe(PROPERTY_COUNT - 1);
    deleted.p100 = "again";
    expect(Object.keys(deleted).at(-1)).toBe("p100");
    expectProperties(untouched, 1000);
    expectProperties(new Constructor(5), 5);
});

test("changing attributes", () => {
    "use strict";
    const Constructor = makeConstructor(PROPERTY_COUNT);
    const [changed, frozen, untouched] = [new Constructor(0), new Constructor(0), new Constructor(0)];
    Object.defineProperty(changed, "p70", { writable: false, enumerable: false });
    expect(() => {
        changed.p70 = 1;
    }).toThrow(TypeError);
    expect(Object.keys(changed).length).toBe(PROPERTY_COUNT - 1);
    Object.defineProperty(changed, "p71", { get: () => "getter" });
    expect(changed.p71).toBe("getter");
    Object.freeze(frozen);
    expect(Object.isFrozen(frozen)).toBeTrue();
    expect(() => {
        frozen.p199 = 1;
    }).toThrow(TypeError);
    untouched.p70 = untouched.p71 = untouched.p199 = 1;
    expect(untouched.p70 + untouched.p71 + untouched.p199).toBe(3);
});

test("computed keys and other prototypes", () => {
    const Constructor = makeConstructor(PROPERTY_COUNT);
    const [computed, reparented, untouched] = [new Constructor(0), new Constructor(0), new Constructor(0)];
    for (let i = 0; i < 100; ++i) computed["q" + i] = i;
    expect(Object.keys(computed).length).toBe(PROPERTY_COUNT + 100);
    expect(computed.q99 + computed.p199).toBe(298);
    Object.setPrototypeOf(reparented, { inherited: "yes" });
    expect(reparented.inherited).toBe("yes");
    expectProperties(reparented, 0);
    expectProperties(untouched, 0);
});

test("instances as prototypes", () => {
    const Constructor = makeConstructor(PROPERTY_COUNT);
    const prototype = new Constructor(0);
    const object = Object.create(prototype);
    expect(object.p150).toBe(150);
    prototype.p150 = "changed";
    prototype.added = "added";
    expect(object.p150).toBe("changed");
    expect(object.added).toBe("added");
    expect("added" in new Constructor(0)).toBeFalse();
});

test("setters added to the prototype later", () => {
    const Constructor = makeConstructor(PROPERTY_COUNT);
    expectProperties(new Constructor(0), 0);
    const seen = [];
    Object.defineProperty(Constructor.prototype, "p150", {
        set(value) {
            seen.push(value);
        },
    });
    const instance = new Constructor(1);
    expect(seen.join()).toBe("151");
    expect(Object.hasOwn(instance, "p150")).toBeFalse();
    expect(instance.p151).toBe(152);
});

test("class fields", () => {
    const Class = makeClass(PROPERTY_COUNT);
    class Derived extends Class {
        last = "last";
    }
    for (let i = 0; i < 3; ++i) {
        const instance = new Derived();
        expect(Object.keys(instance).length).toBe(PROPERTY_COUNT + 1);
        expect(instance.f0 + instance.f199).toBe(199);
        expect(instance.last).toBe("last");
        instance.f0 = "changed";
    }
});

test("constructors that share their first properties", () => {
    const first = makeConstructor(PROPERTY_COUNT);
    const body = [];
    for (let i = 0; i < PROPERTY_COUNT; ++i) body.push(`this.p${i} = ${i}; if (${i} === flag) this.extra = flag;`);
    const second = new Function("flag", body.join("\n"));
    second.prototype = first.prototype;
    const plain = new first(0);
    for (const flag of [10, 64, 65, 150, 199]) {
        const instance = new second(flag);
        expect(Object.keys(instance).indexOf("extra")).toBe(flag + 1);
        expect(instance.extra).toBe(flag);
        expect(instance.p199).toBe(199);
    }
    expectProperties(plain, 0);
});
