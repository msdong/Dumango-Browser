#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause
#

"""The parts of the generated programs that use what the JIT has code of its own for beyond plain objects and arrays:
classes with fields and private members, generators, collections, typed arrays and views over resizable and detachable
buffers, subclasses of Array, regular expressions, closures and the statements that go with them.

Mixed into generator.py's Generator, whose rules hold here too: loops end, statements are on lines of their own.
"""

from typing import List

# NB: The buffers can shrink, grow and go away, which code that cached their length or address must notice.
GLOBALS = """\
class List extends Array {}
const list = new List();
const map = new Map([[1, "one"], ["a", 2], [NaN, 3], [0, "zero"]]);
const set = new Set([1, "a", NaN, 0]);
const weakMap = new WeakMap([[objects[0], 1], [shared, "shared"]]);
const weakSet = new WeakSet([objects[1], shared]);
const intBuffer = new ArrayBuffer(16, { maxByteLength: 64 });
const ints = new Int32Array(intBuffer);
const floatBuffer = new ArrayBuffer(32);
const floats = new Float64Array(floatBuffer);
const singles = new Float32Array(4);
const bytes = new Uint8ClampedArray(8);
const bigs = new BigInt64Array(2);
const viewBuffer = new ArrayBuffer(24, { maxByteLength: 48 });
const view = new DataView(viewBuffer);"""

BUILTIN_PERTURBATIONS = [
    "intBuffer.resize(8);",
    "intBuffer.resize(0);",
    "intBuffer.resize(64);",
    "viewBuffer.resize(4);",
    "viewBuffer.resize(48);",
    "floatBuffer.transfer();",
    "viewBuffer.transfer();",
    'Map.prototype.get = function () { return "patched"; };',
    "Set.prototype.has = function () { return 7; };",
    "DataView.prototype.getInt32 = function () { return 0.25; };",
    'RegExp.prototype.exec = function () { return null; };',
    'Array.prototype[Symbol.iterator] = function* () { yield "patched"; };',
    'List.prototype[2] = "from List.prototype";',
    'Object.defineProperty(List.prototype, "1", { set(value) { __record(value); }, configurable: true });',
    "Object.freeze(list);",
    "list.length = 1;",
    'list.name = "list";',
    "map.clear();",
    "set.clear();",
    "Object.freeze(instances[0]);",
    'Object.defineProperty(C0.prototype, "f0", { set(value) { __record("setter"); }, configurable: true });',
    'C0.prototype.method = function () { return "replaced"; };',
    "Object.setPrototypeOf(C0, null);",
    "Object.setPrototypeOf(C0.prototype, { method: 1 });",
]

BUILTIN_ARGUMENTS = [
    "list",
    "map",
    "ints",
    "floats",
    "view",
    "instances[i & 1]",
    "instances[i & 1]",
    "new List(1, 2.5, 3)",
    "new C0(i, 1.5)",
    "(function* () { yield 1; yield 2.5; })()",
    "i / 4",
    "-i",
]

REGEXPS = [
    "/a/",
    "/[0-9]+/g",
    "/^\\d/",
    "/(\\w)\\1/",
    "/\\bx|e\\b/g",
    "/[^a-f]/gi",
    "/(?<=1)\\d/",
    "/(?!a)[a-z]{1,2}/g",
    "/\\u00e9|\\s/u",
    "/$/g",
    "/(?:)/g",
    "/(?<k>\\d)(\\.)?/",
    "/[\\p{L}--[a-c]]/v",
    "/e$/m",
]


class BuiltinsMixin:
    """The generator of the expressions, statements, classes and generators described above."""

    def regexp(self) -> str:
        return self.random.choice(REGEXPS)

    def view_index(self, context) -> str:
        if self.random.random() < 0.7:
            return f"({self.operand(context)} & 15)"
        return self.operand(context)

    def builtin_expression(self, context, depth: int) -> str:
        r = self.random
        a = self.expression(context, depth + 1)
        b = self.operand(context)
        typed = r.choice(["ints", "floats", "singles", "bytes", "bigs", "list"])
        kind = r.choice(["Int8", "Uint8", "Int16", "Uint16", "Int32", "Uint32", "Float32", "Float64", "BigInt64"])
        endian = r.choice(["", ", true", ", false", f", {b}"])
        instance = f"new C{r.randrange(self.class_count)}({a}, {b})" if self.class_count else "shared"
        choices = [
            f"map.get({a})",
            f"map.has({a})",
            f"map.set({a}, {b}).size",
            f"map.delete({a})",
            f"set.has({a})",
            f"set.add({a}).size",
            f"set.delete({a})",
            f"weakMap.get({a})",
            f"weakMap.has({a})",
            f"weakSet.has({a})",
            f"view.get{kind}({self.view_index(context)}{endian})",
            f"view.get{kind}({self.view_index(context)}{endian})",
            f"view.set{kind}({self.view_index(context)}, {a}{endian})",
            f"{typed}[{a} & 3]",
            f"{typed}[{b}]",
            f"({typed}[{b} & 3] = {a})",
            f"{typed}.length",
            f"{typed}.at({a})",
            f"{typed}.indexOf({a})",
            f"Math.{r.choice(['sqrt', 'fround', 'trunc', 'round', 'sign', 'clz32', 'ceil'])}({a})",
            f"Number.isInteger({a})",
            f"parseInt({a})",
            f"{self.regexp()}.test({a})",
            f"String({a}).replace({self.regexp()}, {self.string_literal()})",
            f"String({a}).match({self.regexp()})",
            f"String({a}).search({self.regexp()})",
            f"String({a}).split({self.regexp()}).length",
            f"String({a}).indexOf({b})",
            f"[{a}, {b}].map((e) => e + {self.operand(context)})",
            f"[{a}, , {b}].filter((e) => e !== {self.operand(context)}).length",
            f"[{a}, {b}, 0.5].reduce((sum, e) => sum + e)",
            f"[{a}, {b}].includes({self.operand(context)})",
            f"[{a}, {b}, 1].slice({self.operand(context)}).length",
            f"[...[{a}, {b}]].concat({self.operand(context)}).length",
            f"(({{ x, ...others }}) => others)(Object({a}))",
            f"((first, ...others) => others)({a}, {b}, {self.operand(context)})",
            f"((...all) => all.length + all[{r.randrange(3)}])({a}, {b})",
            f"Object.entries(Object({b})).length",
            f"{instance}.f0",
            f"{instance}.method({b})",
            f"{instance}.hidden",
            f"instances[{b} & 1].f{r.randrange(3)}",
            f"instances[{b} & 1].method({a})",
            f"instances[{b} & 1].hidden",
            f"C0.owns({b})",
        ]
        if self.generators and context.loop_depth == 0:
            name, arity = r.choice(self.generators)
            arguments = ", ".join(self.operand(context) for _ in range(arity))
            choices += [f"[...{name}({arguments})]", f"{name}({arguments}).next().value"] * 2
        return r.choice(choices)

    def builtin_statement(self, context, indent: str) -> None:
        r = self.random
        emit = self.lines.append
        a = self.expression(context)
        b = self.operand(context)
        typed = r.choice(["ints", "floats", "singles", "bytes", "bigs", "list"])
        choice = r.randrange(14)
        if context.is_generator and r.random() < 0.5:
            if r.random() < 0.5:
                emit(f"{indent}yield {a};")
            else:
                emit(f"{indent}let {self.new_local(context)} = yield {a};")
        elif choice == 0:
            emit(f"{indent}{typed}[{self.index(context)}] = {a};")
        elif choice == 1:
            name = self.new_local(context)
            emit(f"{indent}let {name} = new {r.choice(['List', 'Array'])}();")
            emit(f"{indent}for (let k = 0; k < {r.choice([3, 9, 20])}; ++k) {{")
            emit(f"{indent}    {name}[{r.choice(['k', 'k', 'k * 2', '(k * 5) % 7'])}] = {r.choice([a, 'k', 'k / 2', b])};")
            emit(f"{indent}}}")
        elif choice == 2 and context.assignable():
            emit(f"{indent}{r.choice(context.assignable())} {r.choice(['??=', '||=', '&&=', '**=', '>>>=', '%=', '/='])} {a};")
        elif choice == 3 and context.assignable():
            target = r.choice(context.assignable())
            name = self.new_local(context)
            emit(f"{indent}let {name} = () => {{")
            emit(f"{indent}    {target} = {a};")
            emit(f"{indent}    return {target};")
            emit(f"{indent}}};")
            emit(f"{indent}__record({name}());")
        elif choice == 4:
            emit(f"{indent}switch ({a}) {{")
            for case in r.sample(["0", "1", "2", "3", '"a"', '"12"', "undefined", "true", "1.5"], r.randint(2, 5)):
                emit(f"{indent}case {case}:")
                emit(f"{indent}    __record({self.operand(context)});")
                if r.random() < 0.6:
                    emit(f"{indent}    break;")
            emit(f"{indent}default:")
            emit(f"{indent}    __record({b});")
            emit(f"{indent}}}")
        elif choice == 5:
            # NB: The iterated collection could grow in the loop, so that the loop counts its rounds.
            emit(f"{indent}{{ let rounds = 0; for (const element of {r.choice(['map', 'set', 'list', 'ints', 'floats', b])}) {{")
            emit(f"{indent}    __record(element);")
            emit(f"{indent}    if (++rounds > {r.choice([2, 5, 12])}) break;")
            emit(f"{indent}}} }}")
        elif choice == 6 and self.generators and context.loop_depth == 0:
            name, arity = r.choice(self.generators)
            iterator = self.new_local(context)
            emit(f"{indent}let {iterator} = {name}({', '.join(self.operand(context) for _ in range(arity))});")
            emit(f"{indent}__record({iterator}.next({b}).value);")
            emit(f"{indent}__record({iterator}.{r.choice(['next', 'next', 'return'])}({a}).value);")
            emit(f"{indent}for (const element of {iterator}) __record(element);")
        elif choice == 7:
            first, second = self.new_local(context), self.new_local(context)
            emit(f"{indent}let {{ x: {first} = {b}, ...{second} }} = Object({a});")
        elif choice == 8:
            # NB: Not of a proxy or an iterator that never ends: every iterable of these programs ends.
            first, second = self.new_local(context), self.new_local(context)
            emit(f"{indent}let [{first} = {b}, ...{second}] = [{a}, {self.operand(context)}, 2.5];")
        elif choice == 9:
            receiver = r.choice(["shared", "instances[0]", "instances[1]", "globalObject"])
            emit(f"{indent}{receiver}.{r.choice(['x', 'y', 'f0', 'f1'])}{r.choice([' += 0.5', '++', ' *= 1.5', ' -= 1'])};")
        elif choice == 10:
            emit(f"{indent}instances[{b} & 1].{r.choice(['f0', 'f1', 'f2', 'hidden'])} = {a};")
        elif choice == 11:
            emit(f"{indent}try {{")
            emit(f"{indent}    if ({a}) return {b};")
            emit(f"{indent}}} finally {{")
            emit(f"{indent}    __record({self.operand(context)});")
            emit(f"{indent}}}")
        elif choice == 12:
            emit(f"{indent}outer: for (let m = 0; m < 4; ++m) {{")
            emit(f"{indent}    for (let n = 0; n < 4; ++n) {{")
            emit(f"{indent}        if (m * n === {r.choice([2, 3, 6])}) {r.choice(['break', 'continue'])} outer;")
            emit(f"{indent}        {typed}[m] {r.choice(['=', '='])} n * {r.choice(['0.5', '2', '1073741824'])};")
            emit(f"{indent}    }}")
            emit(f"{indent}}}")
        else:
            emit(f"{indent}__record({self.builtin_expression(context, 0)});")

    def generator_function(self, index: int, context_type) -> None:
        r = self.random
        parameters = [f"q{index}_{k}" for k in range(r.randint(1, 2))]
        name = f"g{index}"
        self.lines.append(f"function* {name}({', '.join(parameters)}) {{")
        context = context_type(self, parameters, 0)
        context.is_generator = True
        self.lines.append(f"    let received = yield {self.expression(context)};")
        context.locals.append("received")
        self.statements(context, r.randint(1, 5), "    ")
        self.lines.append(f"    yield {self.expression(context)};")
        self.lines.append(f"    return {self.expression(context)};")
        self.lines.append("}")
        self.generators.append((name, len(parameters)))

    def class_declaration(self, index: int, context_type) -> None:
        r = self.random
        emit = self.lines.append
        base = r.choice(["", "", "Shape0", "Shape1", "Array", "List", f"C{index - 1}" if index else ""])
        emit(f"class C{index}{' extends ' + base if base else ''} {{")
        # NB: A field initializer sees the fields before it, and the ones after it as undefined.
        this = context_type(self, [f"this.f{k}" for k in range(3)] + ["this.#hidden"], 0)
        fields = [f"f{k} = {self.expression(this, 1)};" for k in range(r.randint(0, 3))]
        fields.append(f"#hidden = {self.expression(context_type(self, ['this.f0'], 0), 1)};")
        if r.random() < 0.3:
            fields.append(f"[{self.string_literal()}] = {self.literal()};")
        if r.random() < 0.3:
            fields.append(f"closure = () => this.f{r.randrange(3)};")
        if r.random() < 0.3:
            fields.append(f"static shared = {self.literal()};")
        # NB: The private name is declared in the class, wherever the field is.
        r.shuffle(fields)
        for field in fields:
            emit(f"    {field}")
        if r.random() < 0.6:
            emit("    constructor(a, b) {")
            if base:
                # NB: An array of the length of an argument could be huge.
                emit("        super();" if base in ("Array", "List") or base.startswith("C") else "        super(a, b);")
            emit(f"        this.f{r.randrange(4)} = {r.choice(['a', 'b', 'a + b', 'a * 0.5'])};")
            emit("    }")
        elif base:
            emit("    constructor(a, b) {")
            emit("        super();")
            emit("    }")
        method = context_type(self, ["p", "this.f0", "this.f1", "this.#hidden"], 0)
        emit("    method(p) {")
        self.statements(method, r.randint(0, 2), "        ")
        emit(f"        return {self.expression(method)};")
        emit("    }")
        emit("    get hidden() {")
        emit("        return this.#hidden;")
        emit("    }")
        emit("    set hidden(value) {")
        emit(f"        this.#hidden {r.choice(['=', '+=', '??='])} value;")
        emit("    }")
        emit("    static owns(value) {")
        emit("        return #hidden in value;")
        emit("    }")
        emit("}")
        self.class_count = index + 1

    def record_globals(self) -> List[str]:
        return [
            "{ let rounds = 0; map.forEach((value, key) => { if (++rounds < 32) { __record(key); __record(value); } }); }",
            "{ let rounds = 0; set.forEach((value) => { if (++rounds < 32) __record(value); }); }",
            "__record([list, list.length, ints, floats, singles, bytes, bigs.length]);",
            "__record([instances[0], instances[1], shared, objects]);",
        ]
