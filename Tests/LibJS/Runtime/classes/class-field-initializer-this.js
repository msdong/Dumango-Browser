// Field initializers have their own `this`, which arrow functions and direct eval inside read through the environment.
test("this, super and new.target in field initializers", () => {
    class A {
        x = this;
        y = () => this;
        z = eval("this");
        w = new.target;
        q = (() => new.target)();
        static s = this;
    }
    const a = new A();
    expect(a.x).toBe(a);
    expect(a.y()).toBe(a);
    expect(a.z).toBe(a);
    expect(a.w).toBeUndefined();
    expect(a.q).toBeUndefined();
    expect(A.s).toBe(A);

    class B {
        m() {
            return 7;
        }
    }
    class C extends B {
        f = super.m();
        g = () => super.m();
        h = this.f + 1;
    }
    const c = new C();
    expect(c.f).toBe(7);
    expect(c.g()).toBe(7);
    expect(c.h).toBe(8);
});

test("classes inside arrow functions and functions", () => {
    const makeClass = () =>
        class {
            v = this;
        };
    const K = makeClass();
    const k = new K();
    expect(k.v).toBe(k);

    function outer() {
        const self = this;
        return class {
            v = this !== self;
            arrow = () => this !== self;
        };
    }
    const o = new (outer.call({}))();
    expect(o.v).toBeTrue();
    expect(o.arrow()).toBeTrue();
});
